// The quiet cells of a volcanic block (#9777) draw as a section of their own, and everything that changes the ground's
// material while the block stands reaches both sections. And what a region's ground leaves behind when it goes (#10248).

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcQuietVolcanicGround.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcWaterOwnershipService.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTerrainMeshRep.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PSOPrecache.h"
#include "StaticMeshResources.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

using AcQuietVolcanicGround::AllCells;
using AcQuietVolcanicGround::FindCells;
using AcQuietVolcanicGround::FindVariantPath;
using AcQuietVolcanicGround::FullSlot;
using AcQuietVolcanicGround::QuietSlot;

static constexpr const TCHAR* VariantFolder = TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/");

static UMaterialInterface* LoadQuietTestVariant(const TCHAR* Name)
{
	return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("%s%s.%s"), VariantFolder, Name, Name));
}

/** A flat block of 8 x 8 cells, two triangles each, drawn with QuietCells as its second section. */
static UStaticMesh* BuildQuietTestBlock(const UObject& Owner, uint64 QuietCells, FString& OutError)
{
	constexpr int32 Side = 9;
	constexpr double CellCm = 2400.0;
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> Uvs;
	TArray<FLinearColor> Colors;
	TArray<int32> Triangles;
	for (int32 X = 0; X < Side; ++X)
	{
		for (int32 Y = 0; Y < Side; ++Y)
		{
			Positions.Emplace(X * CellCm, -Y * CellCm, 0.0);
			Normals.Add(FVector::UpVector);
			Uvs.Emplace(X / 8.0, Y / 8.0);
			Colors.Add(FLinearColor::White);
			if (X < Side - 1 && Y < Side - 1)
			{
				const int32 First = X * Side + Y;
				Triangles.Append({First, First + Side, First + 1, First + 1, First + Side, First + Side + 1});
			}
		}
	}
	AcTerrainMeshRep::FTerrainMeshDescriptions Descriptions;
	Descriptions.QuietCells = QuietCells;
	if (!AcTerrainMeshRep::PopulateTerrainMeshDescriptions(Positions, Normals, Uvs, Colors, Triangles, nullptr, 0.0f, Descriptions))
	{
		OutError = Descriptions.Error;
		return nullptr;
	}
	// As the streamer's worker does. A block built without it has its slots numbered by its sections in an editor that draws.
	AcTerrainMeshRep::PrepareTerrainRenderData(Descriptions);
	return AcTerrainMeshRep::BuildTerrainStaticMeshFromDescriptions(&Owner, Descriptions, 0.0f, OutError);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcQuietGroundCellsTest, "Mattekar.World.VolcanicTerrain.QuietCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcQuietGroundCellsTest::RunTest(const FString&)
{
	constexpr int32 Resolution = 32;
	constexpr int32 Padding = 2;
	constexpr int32 PaddedSide = Resolution + 2 * Padding;
	constexpr int32 BytesPerTexel = 2;
	const auto Find = [](int32 X, int32 Y, uint8 Type)
	{
		TArray<uint8> Control;
		Control.Init(1, PaddedSide * PaddedSide * BytesPerTexel);
		Control[((Y + Padding) * PaddedSide + X + Padding) * BytesPerTexel + 1] = Type;
		return FindCells(Control, Resolution, Padding, BytesPerTexel);
	};
	const auto Cell = [](int32 X, int32 Y) { return 1ull << (X * 8 + Y); };
	TestTrue(TEXT("a block without volcanic ground is quiet all over"), Find(5, 5, 3) == AllCells);
	TestTrue(TEXT("lava inside a cell leaves only that cell loud"), Find(9, 14, 25) == ~Cell(2, 3));
	TestTrue(TEXT("lava on a cell's edge is read by the neighbor too"), Find(8, 14, 25) == ~(Cell(2, 3) | Cell(1, 3)));
	TestTrue(TEXT("lava on a cell's corner reaches four cells"),
		Find(8, 12, 25) == ~(Cell(2, 3) | Cell(1, 3) | Cell(2, 2) | Cell(1, 2)));
	TestTrue(TEXT("lava just outside the block reaches its edge cell"), Find(-1, 13, 25) == ~Cell(0, 3));
	TestTrue(TEXT("lava farther out reaches nothing"), Find(-2, 13, 25) == AllCells);
	TestTrue(TEXT("unreadable control splits nothing"), FindCells({}, Resolution, Padding, BytesPerTexel) == 0);

	const auto Variant = [](const TCHAR* Path) { return FindVariantPath(FSoftObjectPath(Path)).ToString(); };
	TestEqual(TEXT("the native ground's quiet variant"), Variant(TEXT("/Game/A/MI_AcSurfaceTerrain_Ultra.MI_AcSurfaceTerrain_Ultra")),
		FString(TEXT("/Game/A/MI_AcSurfaceTerrain_Quiet_Ultra.MI_AcSurfaceTerrain_Quiet_Ultra")));
	TestEqual(TEXT("a region's quiet variant"), Variant(TEXT("/Game/B/MI_WetlandMarsh_Volcanic_Low.MI_WetlandMarsh_Volcanic_Low")),
		FString(TEXT("/Game/B/MI_WetlandMarsh_Quiet_Low.MI_WetlandMarsh_Quiet_Low")));
	TestTrue(TEXT("ground outside the volcanic areas has none"),
		Variant(TEXT("/Game/A/MI_AcSurfaceTerrain_NoVolcanic_Ultra.MI_AcSurfaceTerrain_NoVolcanic_Ultra")).IsEmpty() &&
		Variant(TEXT("/Game/A/MI_AcSurfaceTerrain_Common_Ultra.MI_AcSurfaceTerrain_Common_Ultra")).IsEmpty());

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	struct FCase { uint64 Cells; int32 FullTriangles; int32 QuietTriangles; };
	for (const FCase& Case : {FCase{0, 128, 0}, FCase{Cell(0, 0) | Cell(7, 2) | Cell(3, 7), 122, 6}, FCase{AllCells, 0, 128}})
	{
		FString Error;
		const UStaticMesh* Mesh = BuildQuietTestBlock(*World, Case.Cells, Error);
		if (!TestNotNull(*FString::Printf(TEXT("the block builds %s"), *Error), Mesh))
		{
			return false;
		}
		int32 Drawn[2] = {};
		int32 Sections = 0;
		for (const FStaticMeshSection& Section : Mesh->GetRenderData()->LODResources[0].Sections)
		{
			Drawn[FMath::Clamp(Section.MaterialIndex, 0, 1)] += Section.NumTriangles;
			++Sections;
		}
		TestEqual(TEXT("triangles with the full ground"), Drawn[FullSlot], Case.FullTriangles);
		TestEqual(TEXT("triangles with the quiet ground"), Drawn[QuietSlot], Case.QuietTriangles);
		TestEqual(TEXT("a slot without triangles makes no section to draw"), Sections,
			(Case.FullTriangles > 0 ? 1 : 0) + (Case.QuietTriangles > 0 ? 1 : 0));
		TestTrue(TEXT("the split leaves the block's bounds alone"),
			Mesh->GetBounds().BoxExtent.Equals(FVector(9600.0, 9600.0, 0.0), 1.0));
	}
	return true;
}

/** A streamed volcanic block at the Ultra tier, whose ground takes a region's material without waiting for its pipelines. */
class FAcGroundTestBlock final
{
public:
	static constexpr uint32 Word = 0xA9B4;

	explicit FAcGroundTestBlock(FAutomationTestBase& Test)
	{
		// An editor that draws keeps a block's ground until the region's pipelines are ready, which can take minutes; the game does not.
		Waits = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PSOPrecache.ProxyCreationStrategy"));
		Ultra = LoadQuietTestVariant(TEXT("MI_AcSurfaceTerrain_Ultra"));
		if (!Test.TestNotNull(TEXT("the wait for pipelines can be turned off"), Waits) ||
			!Test.TestNotNull(TEXT("full ground"), Ultra))
		{
			return;
		}
		WaitsBefore = Waits->GetInt();
		bWaitsByConsole = (Waits->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
		Waits->Set(static_cast<int32>(EPSOPrecacheProxyCreationStrategy::AlwaysCreate), ECVF_SetByConsole);
		UWorld::InitializationValues Initialization;
		Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
			.SetTransactional(false).CreateFXSystem(false);
		World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
			true, ERHIFeatureLevel::Num, &Initialization);
		GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
		Assets.Reset(NewObject<UAcAssetLibrary>());
		Assets->SplatMaterial = Ultra->GetMaterial();
		Assets->LoadSurfaceShaderVariants();
		Assets->SetSurfaceShaderTier(3);
		Streamer.Reset(NewObject<UAcWorldStreamer>());
		Streamer->Assets = Assets.Get();
		Streamer->State().VolcanicGroundEnvelopes.Add(Word);

		FString Error;
		AStaticMeshActor* Block = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
		Surface = Block->GetStaticMeshComponent();
		Surface->SetStaticMesh(BuildQuietTestBlock(*World, 1ull, Error));
		Surface->ComponentTags.Add(AcWorldStreamerPrivate::TerrainSplatSurfaceTag);
		Streamer->State().TerrainActors.Add(Word, Block);
		UMaterialInstanceDynamic* Full = UMaterialInstanceDynamic::Create(Ultra, Block);
		Full->SetVectorParameterValue(TEXT("ControlOffset"), FLinearColor(3.0f, 4.0f, 0.0f, 0.0f));
		AcQuietVolcanicGround::SetMaterial(*Surface, *Full);
		Scenery.Reset(NewObject<UAcRegionalScenerySubsystem>(World));
	}

	~FAcGroundTestBlock()
	{
		if (!World)
		{
			return;
		}
		Scenery.Reset();
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
		if (bWaitsByConsole)
		{
			Waits->Set(WaitsBefore, ECVF_SetByConsole);
		}
		else
		{
			Waits->Unset(ECVF_SetByConsole);
		}
	}

	bool IsReady() const { return World != nullptr; }

	/** A region over the block that gives it Ground. */
	UAcRegionalSceneryData* MakeRegion(UMaterialInterface* Ground) const
	{
		UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>();
		Region->TerrainVariants.Add(Ultra, Ground);
		Region->Cells.AddDefaulted_GetRef().Landblocks.Add(Word);
		return Region;
	}

	/** Brings the installed regions onto the block's ground. */
	void Enter()
	{
		Scenery->Update(*Streamer, {Word}, Word, 2);
		FlushAsyncLoading();
		Scenery->Update(*Streamer, {Word}, Word, 2);
	}

	/** Takes them off it, as when the block leaves the streamed area. */
	void Leave() { Scenery->Update(*Streamer, {}, Word, 2); }

	void ChangeTier(int32 Tier)
	{
		Assets->SetSurfaceShaderTier(Tier);
		Streamer->RefreshResidentSurfaceShaderMaterials();
	}

	UWorld* World = nullptr;
	UMaterialInterface* Ultra = nullptr;
	UStaticMeshComponent* Surface = nullptr;
	TStrongObjectPtr<UAcAssetLibrary> Assets;
	TStrongObjectPtr<UAcWorldStreamer> Streamer;
	TStrongObjectPtr<UAcRegionalScenerySubsystem> Scenery;

private:
	IConsoleVariable* Waits = nullptr;
	int32 WaitsBefore = 0;
	bool bWaitsByConsole = false;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetiredGroundTexturesTest, "Mattekar.World.RegionalGround.RetiredGroundKeepsItsTextures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetiredGroundTexturesTest::RunTest(const FString&)
{
	// #10248: rock outcrops wear their block's ground and stand a little longer than the region's ground does. A collection in
	// between freed the region's textures under the material they still drew with.
	FAcGroundTestBlock Block(*this);
	UMaterialInterface* Marsh = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/Shared/MI_WetlandMarsh_Volcanic_Ultra.MI_WetlandMarsh_Volcanic_Ultra"));
	if (!Block.IsReady() || !TestNotNull(TEXT("the region's ground"), Marsh))
	{
		return false;
	}
	UAcRegionalSceneryData* Region = Block.MakeRegion(Marsh);
	const auto MakeField = []() { return UTexture2D::CreateTransient(1, 1); };
	Region->WetlandBank = MakeField();
	Region->WetlandFloor = MakeField();
	Region->WetlandFlood = MakeField();
	Region->TundraContactMask = MakeField();
	Region->MountainContext = MakeField();
	Region->MountainSurface = MakeField();
	Block.Scenery->SetRegions({Region});
	Block.Enter();
	UMaterialInstanceDynamic* Worn = Cast<UMaterialInstanceDynamic>(Block.Surface->GetMaterial(FullSlot));
	if (!TestNotNull(TEXT("the ground"), Worn) || !TestEqual(TEXT("the region's ground"), Worn->Parent.Get(), Marsh))
	{
		return false;
	}
	// What the rest of the world writes to the live ground, and an outcrop that wears it.
	Worn->SetScalarParameterValue(TEXT("WaterDedicatedOwner"), 1.0f);
	UTexture2D* const Plate = MakeField();
	Worn->SetTextureParameterValue(TEXT("WaterOwnership"), Plate);
	AStaticMeshActor* Outcrop = Block.World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	Outcrop->GetStaticMeshComponent()->SetMaterial(0, Worn);

	Block.Leave();
	Block.Scenery->SetRegions({});
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	TestTrue(TEXT("the outcrop still wears the retired ground"), Outcrop->GetStaticMeshComponent()->GetMaterial(0) == Worn);
	UMaterialInstanceDynamic* Restored = Cast<UMaterialInstanceDynamic>(Block.Surface->GetMaterial(FullSlot));
	if (!TestNotNull(TEXT("the block's own ground"), Restored))
	{
		return false;
	}
	TestEqual(TEXT("the block has its own ground back"), Restored->Parent.Get(), Block.Ultra);
	TestEqual(TEXT("with what was written meanwhile"), Restored->K2_GetScalarParameterValue(TEXT("WaterDedicatedOwner")), 1.0f);
	const auto FindOwn = [](const UMaterialInstanceDynamic& Material, FName Name) -> UTexture*
	{
		const FTextureParameterValue* Found = Material.TextureParameterValues.FindByPredicate(
			[Name](const FTextureParameterValue& Value) { return Value.ParameterInfo.Name == Name; });
		return Found ? Found->ParameterValue.Get() : nullptr;
	};
	TestTrue(TEXT("and the textures written meanwhile"), FindOwn(*Restored, TEXT("WaterOwnership")) == Plate);
	for (const TCHAR* const Name : {TEXT("BankField"), TEXT("WoodedField"), TEXT("FloodField"), TEXT("TundraContactMask"),
		TEXT("RidgeContext"), TEXT("RidgeBank")})
	{
		TestTrue(*FString::Printf(TEXT("the retired ground keeps %s"), Name), IsValid(FindOwn(*Worn, Name)));
		TestNull(*FString::Printf(TEXT("the block's own ground has no %s"), Name), FindOwn(*Restored, Name));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcQuietGroundOwnerTest, "Mattekar.World.VolcanicTerrain.QuietGroundFollows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcQuietGroundOwnerTest::RunTest(const FString&)
{
	constexpr uint32 Word = FAcGroundTestBlock::Word;
	FAcGroundTestBlock Block(*this);
	if (!Block.IsReady())
	{
		return false;
	}
	UMaterialInterface* const Ultra = Block.Ultra;
	UStaticMeshComponent* const Surface = Block.Surface;
	FString Error;

	const auto Wears = [this, Surface](const TCHAR* When, const FString& FullName, const FString& QuietName)
	{
		const UMaterialInstanceDynamic* Loud = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(FullSlot));
		const UMaterialInstanceDynamic* Quiet = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(QuietSlot));
		TestEqual(*FString::Printf(TEXT("full section %s"), When), GetNameSafe(Loud ? Loud->Parent.Get() : nullptr), FullName);
		TestEqual(*FString::Printf(TEXT("quiet section %s"), When), GetNameSafe(Quiet ? Quiet->Parent.Get() : nullptr), QuietName);
	};
	const auto Reads = [this, Surface](const TCHAR* When, FName Scalar, float Expected)
	{
		for (const int32 Slot : {FullSlot, QuietSlot})
		{
			float Value = -1.0f;
			Surface->GetMaterial(Slot)->GetScalarParameterValue(Scalar, Value);
			TestEqual(*FString::Printf(TEXT("%s in section %d %s"), *Scalar.ToString(), Slot, When), Value, Expected);
			FLinearColor Offset = FLinearColor::Black;
			Surface->GetMaterial(Slot)->GetVectorParameterValue(TEXT("ControlOffset"), Offset);
			TestEqual(*FString::Printf(TEXT("the block's own mapping in section %d %s"), Slot, When), Offset.R, 3.0f);
		}
	};
	Wears(TEXT("as spawned"), TEXT("MI_AcSurfaceTerrain_Ultra"), TEXT("MI_AcSurfaceTerrain_Quiet_Ultra"));

	// Water takes the ground, and lets it go.
	FAcWaterTerrainOwnershipBindingV1 Binding;
	Binding.BoundLandblock = Word;
	Binding.StreamGeneration = 1;
	Binding.OwnerEpoch = 1;
	Binding.GridSide = 1;
	Binding.MaximumXcm = 19200;
	Binding.MaximumYcm = 19200;
	TStrongObjectPtr<UAcWaterOwnershipService> Water(NewObject<UAcWaterOwnershipService>(Block.Streamer.Get()));
	TStrongObjectPtr<UTexture2D> Plate(UTexture2D::CreateTransient(1, 1));
	TestTrue(TEXT("the water's textures install"), Water->InstallResources(Binding, *Plate, *Plate, *Plate, Error));
	TestTrue(TEXT("the water takes over"), Water->CommitDedicated(Binding, Error));
	const FName Dedicated(TEXT("WaterDedicatedOwner"));
	Reads(TEXT("under water"), Dedicated, 1.0f);

	// A region comes in, and the origin moves under it.
	const TCHAR* const RegionPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_Volcanic_Ultra.MI_BarrenMountains_Volcanic_Ultra");
	TStrongObjectPtr<UAcRegionalSceneryData> Region(Block.MakeRegion(LoadObject<UMaterialInterface>(nullptr, RegionPath)));
	Block.Scenery->SetRegions({Region.Get()});
	Block.Enter();
	Wears(TEXT("in a region"), TEXT("MI_BarrenMountains_Volcanic_Ultra"), TEXT("MI_BarrenMountains_Quiet_Ultra"));
	Reads(TEXT("in a region"), Dedicated, 1.0f);
	Block.World->OriginLocation = FIntVector(19200, 0, 0);
	Block.Enter();
	for (const int32 Slot : {FullSlot, QuietSlot})
	{
		FLinearColor Offset = FLinearColor::Black;
		Surface->GetMaterial(Slot)->GetVectorParameterValue(TEXT("FrameOffset"), Offset);
		TestEqual(TEXT("the region's frame follows the origin in both sections"), Offset.R, 19200.0f);
	}
	Block.World->OriginLocation = FIntVector::ZeroValue;
	Water->RemoveResources(Word);
	Reads(TEXT("when the water leaves"), Dedicated, 0.0f);

	// A quality change with the region gone.
	Block.Leave();
	Wears(TEXT("when the region leaves"), TEXT("MI_AcSurfaceTerrain_Ultra"), TEXT("MI_AcSurfaceTerrain_Quiet_Ultra"));

	// The quiet variants leave the tundra layers out, so a region that gives the block tundra ground gives it to both.
	for (const TCHAR* Name : {TEXT("Tundra/Shared/MI_TundraPaint_Common_Ultra"), TEXT("BarrenMountains/Shared/MI_BarrenMountains_Tundra_Ultra")})
	{
		const FString Path = FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/%s"), Name);
		UMaterialInterface* Tundra = LoadObject<UMaterialInterface>(nullptr, *Path);
		if (!TestNotNull(*Path, Tundra))
		{
			return false;
		}
		Region->TerrainVariants.Add(Ultra, Tundra);
		Block.Enter();
		Wears(TEXT("in a tundra region"), Tundra->GetName(), Tundra->GetName());
		TestTrue(TEXT("both sections share the region's tundra material"),
			Surface->GetMaterial(FullSlot) == Surface->GetMaterial(QuietSlot));
		Block.Leave();
		Wears(TEXT("when the tundra leaves"), TEXT("MI_AcSurfaceTerrain_Ultra"), TEXT("MI_AcSurfaceTerrain_Quiet_Ultra"));
	}
	Block.ChangeTier(1);
	Wears(TEXT("at Low"), TEXT("MI_AcSurfaceTerrain_Low"), TEXT("MI_AcSurfaceTerrain_Quiet_Low"));
	Reads(TEXT("at Low"), Dedicated, 0.0f);
	return true;
}

#endif
