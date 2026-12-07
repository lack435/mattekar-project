#include "AcBiomeGroundFields.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingDomain.h"
#include "AcBiomeFamilyDressingArtifact.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

/** The golden artifact and its samples, shared with tools/harness/test_biome_ground_cover_fields_v1.py. */
static FString AcbgGoldenDirectory()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"), TEXT("ground_fields_v1")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeGroundFieldsTest,
	"Mattekar.Biome.GroundFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeGroundFieldsTest::RunTest(const FString&)
{
	TArray<uint8> Bytes;
	FString ExpectedText;
	if (!TestTrue(TEXT("golden artifact loads"),
			FFileHelper::LoadFileToArray(Bytes, *(AcbgGoldenDirectory() / TEXT("golden_v1.acbg")))) ||
		!TestTrue(TEXT("golden samples load"),
			FFileHelper::LoadFileToString(ExpectedText, *(AcbgGoldenDirectory() / TEXT("golden_v1.json")))))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Expected;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExpectedText);
	if (!TestTrue(TEXT("golden samples parse"), FJsonSerializer::Deserialize(Reader, Expected) && Expected.IsValid()))
	{
		return false;
	}

	FString Error;
	const TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> Fields = FAcBiomeGroundFields::Parse(Bytes, Error);
	if (!TestTrue(FString::Printf(TEXT("golden artifact parses (%s)"), *Error), Fields.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("channel table"), Fields->GetChannelCount(), static_cast<int32>(Expected->GetNumberField(TEXT("channels"))));
	TestEqual(TEXT("stored blocks"), Fields->GetBlockCount(), Expected->GetArrayField(TEXT("blocks")).Num());
	TestTrue(TEXT("Holtburg's west edge stores fields"), Fields->StoresAny(0xA9B4) && Fields->StoresAny(0xA8B4));
	TestFalse(TEXT("an untouched block stores none"), Fields->StoresAny(0x1010));
	TestEqual(TEXT("an undeclared channel is not found"), Fields->FindChannel(TEXT("coverage.colour")), INDEX_NONE);

	// The C++ sampler reads exactly what the Python one does, so bake and runtime agree.
	for (const TSharedPtr<FJsonValue>& Value : Expected->GetArrayField(TEXT("samples")))
	{
		const TSharedPtr<FJsonObject>& Sample = Value->AsObject();
		const FString Name = Sample->GetStringField(TEXT("channel"));
		const int32 Channel = Fields->FindChannel(Name);
		if (!TestNotEqual(FString::Printf(TEXT("%s is declared"), *Name), Channel, static_cast<int32>(INDEX_NONE)))
		{
			continue;
		}
		const double X = Sample->GetNumberField(TEXT("x_cm"));
		const double Y = Sample->GetNumberField(TEXT("y_cm"));
		TestEqual(FString::Printf(TEXT("%s at (%.0f, %.0f)"), *Name, X, Y),
			Fields->Sample(Channel, X, Y), Sample->GetNumberField(TEXT("value")), 1e-12);
	}

	// Damage anywhere is a parse failure, never a silently different field.
	TArray<uint8> Damaged = Bytes;
	Damaged.Last() ^= 1;
	TestFalse(TEXT("a damaged payload is rejected"), FAcBiomeGroundFields::Parse(Damaged, Error).IsValid());
	Damaged = Bytes;
	Damaged.Add(0);
	TestFalse(TEXT("trailing bytes are rejected"), FAcBiomeGroundFields::Parse(Damaged, Error).IsValid());
	TestFalse(TEXT("a truncated artifact is rejected"),
		FAcBiomeGroundFields::Parse(TConstArrayView<uint8>(Bytes.GetData(), 40), Error).IsValid());

	// An absent tier means every channel is neutral, which is not an error.
	TestFalse(TEXT("an absent tier opens nothing"),
		FAcBiomeGroundFields::OpenTier(FPaths::ProjectSavedDir() / TEXT("NoGroundFieldsHere"), Error).IsValid());
	TestTrue(TEXT("an absent tier is not an error"), Error.IsEmpty());
	// A tier directory without its chunk is a broken bake, not an absent tier.
	const FString BrokenRoot = FPaths::ProjectSavedDir() / TEXT("Automation") / TEXT("GroundFieldsBroken");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FAcBiomeGroundFields::TierFile(BrokenRoot)), true);
	TestFalse(TEXT("a chunkless tier opens nothing"), FAcBiomeGroundFields::OpenTier(BrokenRoot, Error).IsValid());
	TestFalse(TEXT("a chunkless tier is reported"), Error.IsEmpty());
	IFileManager::Get().DeleteDirectory(*BrokenRoot, false, true);

	// The planner samples each compact row's coverage channels at its world position (the
	// golden steers coverage.height to 1.5 at A9B4 (1234, 5678) and leaves (15000, 15000) alone);
	// a sparse Local row, which no kit owns, stays neutral.
	UAcBiomeDressingDomain::FBlockPlanInput Input;
	Input.Landblock = 0xA9B4;
	Input.GroundFields = Fields;
	TArray<FAcBiomeDressingPlacement> Sparse;
	TArray<FAcBiomeDressingPlacement> Compact;
	for (const FIntPoint& Local : {FIntPoint(1234, 5678), FIntPoint(15000, 15000)})
	{
		FAcBiomeDressingPlacement& Row = Compact.AddDefaulted_GetRef();
		Row.Landblock = Input.Landblock;
		Row.LocalXcm = Local.X;
		Row.LocalYcm = Local.Y;
		Sparse.Add(Row);
	}
	UAcBiomeDressingDomain::ApplyGroundFieldShape(Input, Sparse, Compact);
	TestEqual(TEXT("a steered coverage row takes its height"), Compact[0].FieldHeight, 1.5f);
	TestEqual(TEXT("an untouched coverage row stays neutral"), Compact[1].FieldHeight, 1.0f);
	TestEqual(TEXT("a steered coverage row takes its tint"), Compact[0].FieldTint, -0.25f);
	TestEqual(TEXT("an untouched coverage row keeps no tint"), Compact[1].FieldTint, 0.0f);
	TestEqual(TEXT("its scale is not stored, so it stays neutral"), Compact[0].FieldScale, 1.0f);
	TestEqual(TEXT("a sparse row no kit owns stays neutral"), Sparse[0].FieldHeight, 1.0f);

	// A block no region stores still reads each channel's neutral, which need not be the
	// placement default: the lawn's height and tint neutrals are the town look (#2708).
	TArray<uint8> KitBytes;
	if (TestTrue(TEXT("family dressing golden loads"), FFileHelper::LoadFileToArray(KitBytes,
			*FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("tests"),
				TEXT("biome"), TEXT("p0"), TEXT("family_dressing_v1"), TEXT("golden_v1.acbk"))))))
	{
		UAcBiomeDressingDomain::FBlockPlanInput Unsteered;
		Unsteered.Landblock = 0xA0A0;
		Unsteered.GroundFields = Fields;
		Unsteered.FamilyDressing = FAcBiomeFamilyDressingArtifact::Parse(KitBytes, Error);
		const TArray<FAcBiomeFamilyDressingKit>* Kits =
			Unsteered.FamilyDressing ? Unsteered.FamilyDressing->FindKits(Unsteered.Landblock) : nullptr;
		const int32 LawnKit = Kits ? Kits->IndexOfByPredicate([](const FAcBiomeFamilyDressingKit& Kit)
			{ return Kit.Key == TEXT("kit/temperate-lawn"); }) : INDEX_NONE;
		if (TestFalse(TEXT("the unsteered block stores no fields"), Fields->StoresAny(Unsteered.Landblock)) &&
			TestNotEqual(TEXT("the golden kit table holds the lawn"), LawnKit, static_cast<int32>(INDEX_NONE)))
		{
			TArray<FAcBiomeDressingPlacement> Lawn;
			FAcBiomeDressingPlacement& Root = Lawn.AddDefaulted_GetRef();
			Root.Landblock = Unsteered.Landblock;
			Root.LocalXcm = 9600;
			Root.LocalYcm = 9600;
			Root.FamilyKitIndex = LawnKit;
			TArray<FAcBiomeDressingPlacement> NoCompact;
			UAcBiomeDressingDomain::ApplyGroundFieldShape(Unsteered, Lawn, NoCompact);
			const double HeightNeutral = Fields->Sample(Fields->FindChannel(TEXT("kit/temperate-lawn.height")), 0.0, 0.0);
			const double TintNeutral = Fields->Sample(Fields->FindChannel(TEXT("kit/temperate-lawn.tint")), 0.0, 0.0);
			TestTrue(TEXT("the lawn's neutrals differ from the placement default"),
				HeightNeutral != 1.0 && TintNeutral != 0.0);
			TestEqual(TEXT("an unsteered lawn root takes the height neutral"), Root.FieldHeight, static_cast<float>(HeightNeutral));
			TestEqual(TEXT("an unsteered lawn root takes the tint neutral"), Root.FieldTint, static_cast<float>(TintNeutral));
		}
	}

	// The transform composes the sampled shape: exact at neutral, whole and vertical scale
	// otherwise, and height_variation pulls the short grass's key-derived height to its mean.
	FAcBiomeDressingPlacement Grass;
	Grass.SpeciesKey = TEXT("species/short-grass");
	Grass.Landblock = 0x1010;
	Grass.ScaleQ16_16 = 65536;
	Grass.PlacementKey.Bytes[4] = 255;
	Grass.PlacementKey.Bytes[5] = 255;
	const FVector Neutral = Grass.MakeLocalTransform().GetScale3D();
	TestTrue(TEXT("the tallest key draws the range's top"), Neutral.Equals(FVector(1.0, 1.0, 1.18), 1e-5));
	Grass.FieldScale = 2.0f;
	Grass.FieldHeight = 0.5f;
	TestTrue(TEXT("scale and height compose"),
		Grass.MakeLocalTransform().GetScale3D().Equals(FVector(2.0, 2.0, 1.18), 1e-5));
	Grass.FieldScale = 1.0f;
	Grass.FieldHeight = 1.0f;
	Grass.FieldHeightVariation = 0.0f;
	TestTrue(TEXT("no variation draws the mean height"),
		Grass.MakeLocalTransform().GetScale3D().Equals(FVector(1.0, 1.0, 0.90), 1e-5));
	return true;
}

#endif
