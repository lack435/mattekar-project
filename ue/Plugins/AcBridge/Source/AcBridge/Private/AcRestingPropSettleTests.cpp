#include "AcRestingPropSettleComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcGroundItemSettle.h"
#include "AcPrefabLightSlots.h"
#include "AcRuntimeStaticMesh.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcMeshGeometry.h"

// #3966 in miniature: a table top at Z = 75, and props the client placed a little above it.

/** An axis-aligned box from Min to Max, all six faces; collision is two-sided, so winding does not matter. */
static UStaticMesh* CreateSettleTestBox(const FVector3f& Min, const FVector3f& Max)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	const auto AddQuad = [&Data](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : {A, B, C, D})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = FVector3f(0.0f, 0.0f, 1.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	const FVector3f L = Min;
	const FVector3f H = Max;
	AddQuad({L.X, L.Y, H.Z}, {H.X, L.Y, H.Z}, {H.X, H.Y, H.Z}, {L.X, H.Y, H.Z});
	AddQuad({L.X, L.Y, L.Z}, {L.X, H.Y, L.Z}, {H.X, H.Y, L.Z}, {H.X, L.Y, L.Z});
	AddQuad({L.X, L.Y, L.Z}, {H.X, L.Y, L.Z}, {H.X, L.Y, H.Z}, {L.X, L.Y, H.Z});
	AddQuad({L.X, H.Y, L.Z}, {L.X, H.Y, H.Z}, {H.X, H.Y, H.Z}, {H.X, H.Y, L.Z});
	AddQuad({L.X, L.Y, L.Z}, {L.X, L.Y, H.Z}, {L.X, H.Y, H.Z}, {L.X, H.Y, L.Z});
	AddQuad({H.X, L.Y, L.Z}, {H.X, H.Y, L.Z}, {H.X, H.Y, H.Z}, {H.X, L.Y, H.Z});
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

static UStaticMeshComponent* SpawnSettleTestMesh(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetWorldLocation(Location);
	Component->SetStaticMesh(&Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	return Component;
}

static AActor* SpawnBenchOverRidge(UWorld& World, UStaticMesh& Ground, UStaticMesh& SeatMesh, UStaticMesh& FootMesh)
{
	// A ridge between the feet rises above their native bases, but
	// clears the seat even after the feet have reached the ground.
	const FVector Origin(1700, 0, 0);
	SpawnSettleTestMesh(World, Ground, Origin)->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
	UStaticMeshComponent* Ridge = SpawnSettleTestMesh(World, FootMesh, Origin);
	Ridge->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
	Ridge->SetWorldScale3D(FVector(4, 4, 4));
	UStaticMeshComponent* Seat = SpawnSettleTestMesh(World, SeatMesh, Origin + FVector(0, 0, 75));
	AActor* Bench = Seat->GetOwner();
	for (double Offset : {-42.0, 42.0})
	{
		UStaticMeshComponent* Foot = NewObject<UStaticMeshComponent>(Bench);
		Foot->SetMobility(EComponentMobility::Static);
		Foot->SetupAttachment(Seat);
		Foot->SetRelativeLocation(FVector(Offset, 0, -50));
		Foot->SetRelativeScale3D(FVector(1, 1, 5));
		Foot->SetStaticMesh(&FootMesh);
		AcUtil::EnableCameraCollision(Foot);
		Foot->RegisterComponent();
	}
	return Bench;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRestingPropSettleTest,
	"Mattekar.Rendering.Presentation.RestingPropSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestingPropSettleTest::RunTest(const FString& Parameters)
{
	// A 120 x 120 table 75 cm tall, a 10 cm cup, a 24 cm plate 2 cm thick, and a Remastered top 3.5 cm thick.
	UStaticMesh* TableMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 75));
	UStaticMesh* CupMesh = CreateSettleTestBox(FVector3f(-5, -5, 0), FVector3f(5, 5, 10));
	UStaticMesh* PlateMesh = CreateSettleTestBox(FVector3f(-12, -12, 0), FVector3f(12, 12, 2));
	UStaticMesh* TopMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 3.5f));
	UStaticMesh* ThickTopMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 8.0f));
	UStaticMesh* EffectMesh = CreateSettleTestBox(FVector3f(-150, -150, -150), FVector3f(150, 150, 150));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), TableMesh) || !CupMesh || !PlateMesh || !TopMesh || !ThickTopMesh ||
		!EffectMesh ||
		!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Table = SpawnSettleTestMesh(*World, *TableMesh, FVector::ZeroVector);
	UStaticMeshComponent* Cup = SpawnSettleTestMesh(*World, *CupMesh, FVector(-30, 0, 77));
	UStaticMeshComponent* Plate = SpawnSettleTestMesh(*World, *PlateMesh, FVector(30, 0, 76));
	UStaticMeshComponent* PlateCup = SpawnSettleTestMesh(*World, *CupMesh, FVector(30, 0, 79.5));
	UStaticMeshComponent* HighCup = SpawnSettleTestMesh(*World, *CupMesh, FVector(-30, 40, 95));
	AActor* Shell = World->SpawnActor<AActor>();

	const TArray<TWeakObjectPtr<AActor>> CellActors{Table->GetOwner(), Cup->GetOwner(), Plate->GetOwner(),
		PlateCup->GetOwner(), HighCup->GetOwner(), Shell};
	UAcRestingPropSettleComponent::AttachCell(*Shell, CellActors);
	UAcRestingPropSettleComponent* CupSettle = Cup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* PlateSettle = Plate->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* PlateCupSettle = PlateCup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* HighCupSettle = HighCup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	if (!TestNotNull(TEXT("The cup is watched"), CupSettle) || !TestNotNull(TEXT("The plate is watched"), PlateSettle) ||
		!TestNotNull(TEXT("The cup on the plate is watched"), PlateCupSettle) || !TestNotNull(TEXT("The high cup is watched"), HighCupSettle))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestNull(TEXT("A table is furniture, not a resting prop"), Table->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>());

	// The cup floats 2 cm above the table: it is lowered onto it, and measuring from its native place keeps
	// the same answer once it has moved.
	TestNearlyEqual(TEXT("The cup's gap to the table"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	// An effect riding on the cup (#4328: the Snow Pie's glow spheres and falling snow) draws metres across and
	// casts no shadow. It is not the cup's body: counted, its footprint put no column through the cup and
	// measured the table from the effect's underside.
	UStaticMeshComponent* Effect = NewObject<UStaticMeshComponent>(Cup->GetOwner());
	Effect->SetupAttachment(Cup);
	Effect->SetRelativeLocation(FVector(40, 40, 5));
	Effect->SetStaticMesh(EffectMesh);
	Effect->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Effect->SetCastShadow(false);
	Effect->RegisterComponent();
	TestNearlyEqual(TEXT("An effect on the cup does not change its gap"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	Effect->DestroyComponent();
	CupSettle->Apply(-2.0);
	TestTrue(TEXT("The cup rests on the table"), Cup->GetComponentLocation().Equals(FVector(-30, 0, 75), 0.01));
	TestTrue(TEXT("A moved cup is Movable"), Cup->Mobility == EComponentMobility::Movable);
	TestNearlyEqual(TEXT("A moved cup still measures from where the client put it"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);

	// A Remastered top drawn over the table stands 1.5 cm proud of the cup's native base: the cup is lifted out
	// of it.
	UStaticMeshComponent* Top = SpawnSettleTestMesh(*World, *TopMesh, FVector(0, 0, 75));
	TestNearlyEqual(TEXT("A surface standing proud of the base lifts the cup"), CupSettle->MeasureGapCm().Get(99.0), -1.5, 0.05);
	// Undrawn (and left so for the rest of the test), the same top is no surface.
	Top->SetVisibility(false);
	TestNearlyEqual(TEXT("An undrawn surface is not one"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	// A support proud past the raise limit (its top 6 cm up the cup) is found by its upper face, so the cup is
	// reported, not lifted to sit on the support's underside.
	UStaticMeshComponent* ThickTop = SpawnSettleTestMesh(*World, *ThickTopMesh, FVector(0, 0, 75));
	TestNearlyEqual(TEXT("A deep proud support measures to its upper face"), CupSettle->MeasureGapCm().Get(99.0), -6.0, 0.05);
	ThickTop->SetVisibility(false);
	CupSettle->Apply(0.0);
	TestTrue(TEXT("Putting the cup back restores the client's placement"), Cup->GetComponentLocation().Equals(FVector(-30, 0, 77), 0.01));
	TestTrue(TEXT("and the mobility it streamed with"), Cup->Mobility == EComponentMobility::Static);

	// A stack: the plate floats 1 cm over the table, the cup 1.5 cm over the plate. Settling the plate has the
	// cup measure again, and the cup then closes the larger gap down to the plate's new top. Moving the cup
	// on top does not wake the plate beneath it (#8426).
	TestNearlyEqual(TEXT("The plate's gap to the table"), PlateSettle->MeasureGapCm().Get(-1.0), 1.0, 0.05);
	TestNearlyEqual(TEXT("The cup's gap to the plate"), PlateCupSettle->MeasureGapCm().Get(-1.0), 1.5, 0.05);
	PlateCupSettle->SettleUntilSeconds = -1.0;
	PlateSettle->Apply(-1.0);
	TestTrue(TEXT("A settled plate has the cup on it measure again"), PlateCupSettle->SettleUntilSeconds > World->GetTimeSeconds());
	TestNearlyEqual(TEXT("The cup follows the plate down"), PlateCupSettle->MeasureGapCm().Get(-1.0), 2.5, 0.05);
	PlateSettle->SettleUntilSeconds = -1.0;
	PlateCupSettle->Apply(-2.5);
	TestTrue(TEXT("Moving the cup on top does not wake the plate underneath"), PlateSettle->SettleUntilSeconds < 0.0);

	// #8426: two side-by-side overlapping props on the same table (including a center-pivoted peer whose
	// NativeLocation.Z differs while its native base rests on the same surface) ignore each other when
	// measuring the tabletop and never extend each other's settle window.
	UStaticMesh* LumpMesh = CreateSettleTestBox(FVector3f(-8, -8, 0), FVector3f(8, 8, 12));
	UStaticMesh* CenteredLumpMesh = CreateSettleTestBox(FVector3f(-8, -8, -6), FVector3f(8, 8, 6));
	if (TestNotNull(TEXT("Overlapping peer meshes build"), LumpMesh) && CenteredLumpMesh)
	{
		Top->SetVisibility(true);
		UStaticMeshComponent* PeerA = SpawnSettleTestMesh(*World, *LumpMesh, FVector(-20, -30, 75));
		UStaticMeshComponent* PeerB = SpawnSettleTestMesh(*World, *CenteredLumpMesh, FVector(-12, -30, 81));
		const TArray<TWeakObjectPtr<AActor>> PeerActors{PeerA->GetOwner(), PeerB->GetOwner()};
		UAcRestingPropSettleComponent::AttachCell(*Shell, PeerActors);
		UAcRestingPropSettleComponent* PeerASettle = PeerA->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		UAcRestingPropSettleComponent* PeerBSettle = PeerB->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		if (TestNotNull(TEXT("First overlapping peer is watched"), PeerASettle) &&
			TestNotNull(TEXT("Second overlapping peer is watched"), PeerBSettle))
		{
			TestNearlyEqual(TEXT("First peer measures the tabletop, not its neighbor"),
				PeerASettle->MeasureGapCm().Get(99.0), -3.5, 0.05);
			TestNearlyEqual(TEXT("Second peer measures the tabletop despite different pivot Z"),
				PeerBSettle->MeasureGapCm().Get(99.0), -3.5, 0.05);
			PeerBSettle->SettleUntilSeconds = -1.0;
			PeerASettle->Apply(3.5);
			TestTrue(TEXT("Lifting a side-by-side peer does not wake its overlapping neighbor"),
				PeerBSettle->SettleUntilSeconds < 0.0);
			TestNearlyEqual(TEXT("Neighbor still measures the tabletop after the first peer lifts"),
				PeerBSettle->MeasureGapCm().Get(99.0), -3.5, 0.05);
			PeerASettle->SettleUntilSeconds = -1.0;
			PeerBSettle->Apply(3.5);
			TestTrue(TEXT("Lifting the second peer does not wake the first"),
				PeerASettle->SettleUntilSeconds < 0.0);
			TestNearlyEqual(TEXT("First peer stays stable on the tabletop after both lift"),
				PeerASettle->MeasureGapCm().Get(99.0), -3.5, 0.05);
		}
		PeerA->SetVisibility(false);
		PeerB->SetVisibility(false);

		// A dense cluster of 14 overlapping peers sharing a column (matching the 14 copies in 0x57680262):
		// rejecting 13 peers must still stay within MaxRejectedHits and reach the tabletop underneath.
		TArray<UStaticMeshComponent*> ClusterMeshes;
		TArray<TWeakObjectPtr<AActor>> ClusterActors;
		for (int32 Index = 0; Index < 14; ++Index)
		{
			UStaticMeshComponent* ClusterPeer = SpawnSettleTestMesh(*World, *LumpMesh,
				FVector(15.0 + 0.1 * Index, -30.0, 75.0));
			ClusterMeshes.Add(ClusterPeer);
			ClusterActors.Add(ClusterPeer->GetOwner());
		}
		UAcRestingPropSettleComponent::AttachCell(*Shell, ClusterActors);
		if (const UAcRestingPropSettleComponent* ClusterSettle =
			ClusterMeshes[0]->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
			TestNotNull(TEXT("Dense cluster peer is watched"), ClusterSettle))
		{
			TestNearlyEqual(TEXT("A 14-prop overlapping cluster still reaches the tabletop past 13 peers"),
				ClusterSettle->MeasureGapCm().Get(99.0), -3.5, 0.05);
		}
		for (UStaticMeshComponent* ClusterPeer : ClusterMeshes)
		{
			ClusterPeer->SetVisibility(false);
		}
		Top->SetVisibility(false);
	}

	// A cup 20 cm above the table is past the drop limit: measured, so the report can name it.
	TestNearlyEqual(TEXT("A wide gap is measured for the report"), HighCupSettle->MeasureGapCm().Get(-1.0), 20.0, 0.05);
	// Nothing within reach below: a prop held up by nothing drawn has no surface at all.
	Table->SetVisibility(false);
	TestFalse(TEXT("No drawn surface below, no gap"), CupSettle->MeasureGapCm().IsSet());
	Table->SetVisibility(true);

	// #8444: a resting prop over a Remastered authored furniture table (0x0200094D, LongInlaidTable)
	// must measure against the drawn Remastered tabletop instead of skipping a NoCollision replacement
	// over a hidden CameraProxy source, and wake whenever the table swaps in or out.
	{
		UStaticMeshComponent* RetailTable = SpawnSettleTestMesh(*World, *TableMesh, FVector(0, 400, 0));
		UAcAuthoredPropComponent::Attach(*RetailTable, 0x0200094Du);
		UAcAuthoredPropComponent* TableOverlay = RetailTable->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
		if (TestNotNull(TEXT("LongInlaidTable attaches an authored prop overlay"), TableOverlay))
		{
			TableOverlay->PrepareAssets();
			FlushAsyncLoading();
			// First present loads the saved LongInlaidTable mesh so we can place the prop above its drawn top.
			TableOverlay->Present(0.25f, true, false);
			if (TestTrue(TEXT("LongInlaidTable loads its Remastered replacement"),
				TableOverlay->bApplied && !TableOverlay->Parts.IsEmpty() && TableOverlay->Parts[0] != nullptr))
			{
				UStaticMeshComponent* ReplacementTable = TableOverlay->Parts[0];
				const FBox RemasteredBox = AcUtil::DrawnGeometryBox(*ReplacementTable);
				const FVector CenterXY(RemasteredBox.GetCenter().X, RemasteredBox.GetCenter().Y, 0.0);
				// Place a cup 2 cm above the Remastered tabletop (and reset the table to Classic first).
				TableOverlay->Present(0.25f, false, false);
				UStaticMeshComponent* TableCup = SpawnSettleTestMesh(*World, *CupMesh,
					FVector(CenterXY.X, CenterXY.Y, RemasteredBox.Max.Z + 2.0));
				const TArray<TWeakObjectPtr<AActor>> AuthoredCellActors{RetailTable->GetOwner(), TableCup->GetOwner()};
				UAcRestingPropSettleComponent::AttachCell(*Shell, AuthoredCellActors);
				UAcRestingPropSettleComponent* TableCupSettle =
					TableCup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
				if (TestNotNull(TEXT("Cup over authored table is watched"), TableCupSettle))
				{
					// Restored/Classic: retail source table at Z = 75 answers the trace.
					TestNearlyEqual(TEXT("Before Remastered swap, cup measures to the retail table top"),
						TableCupSettle->MeasureGapCm().Get(-99.0), (RemasteredBox.Max.Z + 2.0) - 75.0, 0.1);
					// Swap into Remastered: replacement owns ECC_Camera query, source releases it, and
					// NotifySurfaceChanged wakes the cup to re-measure onto the Remastered tabletop.
					TableCupSettle->SettleUntilSeconds = -1.0;
					TableOverlay->Present(0.25f, true, false);
					TestFalse(TEXT("Remastered hides retail table source"), RetailTable->IsVisible());
					TestFalse(TEXT("Support-surface source drops CameraProxyTag"),
						RetailTable->ComponentHasTag(AcUtil::CameraProxyTag));
					TestEqual(TEXT("Support-surface source releases ECC_Camera"),
						RetailTable->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
					TestEqual(TEXT("Support-surface source keeps weather shelter"),
						RetailTable->GetCollisionResponseToChannel(ECC_GameTraceChannel1), ECR_Block);
					TestTrue(TEXT("Remastered table replacement is visible"), ReplacementTable->IsVisible());
					TestEqual(TEXT("Remastered table carries QueryOnly collision"),
						ReplacementTable->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
					TestEqual(TEXT("Remastered table blocks ECC_Camera"),
						ReplacementTable->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
					TestEqual(TEXT("Remastered table adds no pawn collision"),
						ReplacementTable->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
					TestTrue(TEXT("Swapping table into Remastered wakes resting props above it"),
						TableCupSettle->SettleUntilSeconds > World->GetTimeSeconds());
					const TOptional<double> RemasteredGap = TableCupSettle->MeasureGapCm();
					TestTrue(TEXT("Cup finds a drawn surface on the Remastered table"), RemasteredGap.IsSet());
					if (RemasteredGap.IsSet())
					{
						TestTrue(FString::Printf(TEXT("Cup gap %.2f cm settles onto the Remastered tabletop"), RemasteredGap.GetValue()),
							RemasteredGap.GetValue() >= 1.5 && RemasteredGap.GetValue() <= 4.0);
					}
					// Swap back to Classic: replacement drops its query body, source restores ECC_Camera,
					// and NotifySurfaceChanged wakes the cup again.
					TableCupSettle->SettleUntilSeconds = -1.0;
					TableOverlay->Present(0.25f, false, false);
					TestTrue(TEXT("Classic restores retail table visibility"), RetailTable->IsVisible());
					TestEqual(TEXT("Classic restores retail table ECC_Camera"),
						RetailTable->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
					TestEqual(TEXT("Classic disables replacement table query body"),
						ReplacementTable->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
					TestTrue(TEXT("Swapping table back to Classic wakes resting props above it"),
						TableCupSettle->SettleUntilSeconds > World->GetTimeSeconds());
					TestNearlyEqual(TEXT("After Classic swap, cup measures back to the retail table top"),
						TableCupSettle->MeasureGapCm().Get(-99.0), (RemasteredBox.Max.Z + 2.0) - 75.0, 0.1);
				}

				// Review follow-up (#8444): an authored tableware prop settled onto the Remastered table
				// must clear its cached support offset and HasSettledSupport when the table later hides
				// or streams out, even after SupportRetrySeconds has expired.
				TableOverlay->Present(0.25f, true, false);
				UStaticMeshComponent* BookMesh = SpawnSettleTestMesh(*World, *CupMesh,
					FVector(CenterXY.X, CenterXY.Y, RemasteredBox.Max.Z + 3.0));
				UAcAuthoredPropComponent::Attach(*BookMesh, 0x02000153u);
				UAcAuthoredPropComponent* BookOverlay = BookMesh->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
				const TArray<TWeakObjectPtr<AActor>> BookCellActors{BookMesh->GetOwner()};
				UAcRestingPropSettleComponent::AttachCell(*Shell, BookCellActors);
				UAcRestingPropSettleComponent* BookSettle =
					BookMesh->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
				if (TestNotNull(TEXT("Tableware book overlay attaches"), BookOverlay) &&
					TestNotNull(TEXT("Tableware book settle component attaches"), BookSettle))
				{
					BookOverlay->PrepareAssets();
					FlushAsyncLoading();
					BookOverlay->Present(0.25f, true, false);
					if (TestTrue(TEXT("Tableware book loads and settles onto the Remastered table"),
						BookOverlay->bApplied && !BookOverlay->Parts.IsEmpty() &&
						UAcAuthoredPropComponent::HasSettledSupport(*BookMesh->GetOwner())))
					{
						const FVector MountLocation = BookOverlay->PartMount().GetLocation();
						TestFalse(TEXT("Tableware book has a non-zero table offset while settled"),
							BookOverlay->Parts[0]->GetRelativeLocation().Equals(MountLocation, 0.1));
						// Expire the retry window, then hide/restore the table.
						BookOverlay->SupportRetrySeconds = 0.0f;
						// An origin rebase moves all alike: no prop looks for its table again (#9476).
						const FVector OriginShift(1000.0, 0.0, 0.0);
						BookMesh->GetOwner()->ApplyWorldOffset(OriginShift, false);
						BookOverlay->Present(0.25f, true, false);
						TestTrue(TEXT("Moving the world's origin keeps the settled tableware as it is"),
							BookOverlay->SupportRetrySeconds <= 0.0f);
						BookMesh->GetOwner()->ApplyWorldOffset(-OriginShift, false);
						BookSettle->SettleUntilSeconds = -1.0;
						TableOverlay->Present(0.25f, false, false);
						TestFalse(TEXT("Removing the Remastered table clears HasSettledSupport"),
							UAcAuthoredPropComponent::HasSettledSupport(*BookMesh->GetOwner()));
						TestTrue(TEXT("Removing the Remastered table clears the tableware offset"),
							BookOverlay->Parts[0]->GetRelativeLocation().Equals(MountLocation, 0.01));
						TestTrue(TEXT("Removing the Remastered table wakes the generic settler"),
							BookSettle->SettleUntilSeconds > World->GetTimeSeconds());
					}
				}
			}
		}
	}

	// A mirrored rig supplies posed bounds instead of a static item mesh. The scaled Academy
	// books exceed the generic prop-size limit but are known tabletop items.
	{
		const FVector TableOrigin(1500, 0, 0);
		UStaticMeshComponent* RetailTable = SpawnSettleTestMesh(*World, *TableMesh, TableOrigin);
		AActor* TableOwner = RetailTable->GetOwner();
		UAcAuthoredPropComponent::Attach(*RetailTable, 0x0200129Du);
		UAcAuthoredPropComponent* Overlay = TableOwner->FindComponentByClass<UAcAuthoredPropComponent>();
		UStaticMeshComponent* DrawnTop = NewObject<UStaticMeshComponent>(TableOwner);
		DrawnTop->SetupAttachment(RetailTable);
		DrawnTop->SetRelativeLocation(FVector(0, 0, 69.0));
		DrawnTop->SetStaticMesh(TopMesh);
		AcUtil::PrepareCameraBody(*DrawnTop);
		DrawnTop->RegisterComponent();
		Overlay->Parts.Add(DrawnTop);
		Overlay->bLoadAttempted = true;
		Overlay->Present(0.25f, true, false);

		AActor* MirroredBook = World->SpawnActor<AActor>();
		const FBox BookPose(FVector(-29, -18, 0), FVector(29, 18, 4));
		const FBox NativeBounds = BookPose.TransformBy(FTransform(FRotator(0, 45, 0), TableOrigin + FVector(0, 0, 79.5)));
		const auto Measure = [&](const FBox& Box)
		{
			return UAcRestingPropSettleComponent::MeasureMirroredSupportLift(*MirroredBook, Box, BookPose.GetSize(), true);
		};
		TestNearlyEqual(TEXT("A rotated mirrored book lowers onto the drawn tabletop"), Measure(NativeBounds), -7.0, 0.05);
		TestEqual(TEXT("A large generic prop stays at its placed height"),
			UAcRestingPropSettleComponent::MeasureMirroredSupportLift(*MirroredBook, NativeBounds, BookPose.GetSize(), false), 0.0);
		TestEqual(TEXT("A distant prop stays at its placed height"), Measure(NativeBounds.ShiftBy(FVector(0, 0, 30))), 0.0);
		Overlay->Present(0.25f, false, false);
		TestEqual(TEXT("Removing the Remastered support clears the mirrored book lift"), Measure(NativeBounds), 0.0);
	}

	// #4426 outdoors: a bronze gear 42 cm across and 6 thick floats 2 cm over the ground, and its twin is set 3 cm
	// into it. The floating one comes down; the set one is touching, not lifted out of the ground.
	UStaticMesh* GroundMesh = CreateSettleTestBox(FVector3f(-200, -200, -10), FVector3f(200, 200, 0));
	UStaticMesh* GearMesh = CreateSettleTestBox(FVector3f(-21, -21, 0), FVector3f(21, 21, 6));
	if (TestNotNull(TEXT("Outdoor meshes build"), GroundMesh) && GearMesh)
	{
		UStaticMeshComponent* Ground = SpawnSettleTestMesh(*World, *GroundMesh, FVector(500, 0, 0));
		Ground->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
		UStaticMeshComponent* Gear = SpawnSettleTestMesh(*World, *GearMesh, FVector(420, 0, 2));
		UStaticMeshComponent* SetGear = SpawnSettleTestMesh(*World, *GearMesh, FVector(580, 0, -3));
		UAcRestingPropSettleComponent::AttachOutdoor(*Gear->GetOwner(), 0);
		UAcRestingPropSettleComponent::AttachOutdoor(*SetGear->GetOwner(), 0);
		UAcRestingPropSettleComponent::AttachOutdoor(*Ground->GetOwner(), 0);
		const UAcRestingPropSettleComponent* GearSettle = Gear->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		const UAcRestingPropSettleComponent* SetGearSettle = SetGear->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		TestNull(TEXT("The ground is no resting prop"), Ground->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>());
		if (TestNotNull(TEXT("The outdoor gear is watched"), GearSettle) && TestNotNull(TEXT("and its set twin"), SetGearSettle))
		{
			TestNearlyEqual(TEXT("The gear's gap to the ground"), GearSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
			TestNearlyEqual(TEXT("Ground over a base is contact, not a lift"), SetGearSettle->MeasureGapCm().Get(-1.0), 0.0, 0.05);
			// The same ground as an ordinary static (a Remastered step) still lifts it.
			Ground->GetOwner()->Tags.Remove(TEXT("AcTerrainSurface"));
			TestNearlyEqual(TEXT("A static proud of the base still lifts"), SetGearSettle->MeasureGapCm().Get(99.0), -3.0, 0.05);
		}
	}

	// Outdoor identity, not the size alone, admits the cauldron. Its ladle
	// and any attached effect travel with it. A load above it vetoes the drop.
	if (GroundMesh && TableMesh && CupMesh)
	{
		UStaticMeshComponent* Floor = SpawnSettleTestMesh(*World, *GroundMesh, FVector(1200, 0, 0));
		Floor->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
		UStaticMeshComponent* Pot = SpawnSettleTestMesh(*World, *TableMesh, FVector(1200, 0, 28.3));
		AActor* Owner = Pot->GetOwner();
		UAcRestingPropSettleComponent::AttachOutdoor(*Owner, 0x0200011F);
		TestNull(TEXT("Table with the same bounds stays put"), Owner->FindComponentByClass<UAcRestingPropSettleComponent>());
		UAcRestingPropSettleComponent::AttachOutdoor(*Owner, 0x01000687);
		TestNull(TEXT("Brazier with separate smoke stays put"), Owner->FindComponentByClass<UAcRestingPropSettleComponent>());
		UAcRestingPropSettleComponent::AttachOutdoor(*Owner, 0x02000A3F);
		if (UAcRestingPropSettleComponent* Large = Owner->FindComponentByClass<UAcRestingPropSettleComponent>())
		{
			TestNearlyEqual(TEXT("Camp pot gap"), Large->MeasureLargeGapCm().Get(-1.0), 28.3, 0.05);
			TestNull(TEXT("Free pot"), Large->LargeSkipReason);
			USceneComponent* PotEffect = NewObject<USceneComponent>(Owner);
			PotEffect->SetupAttachment(Pot);
			PotEffect->SetRelativeLocation(FVector(0, 0, 80));
			PotEffect->RegisterComponent();
			Large->Apply(-28.3);
			TestNearlyEqual(TEXT("Attached effect follows pot"), PotEffect->GetComponentLocation().Z, 80.0, 0.05);
			Large->Apply(0.0);
			TestNearlyEqual(TEXT("Original position restored"), Pot->GetComponentLocation().Z, 28.3, 0.05);
			SpawnSettleTestMesh(*World, *CupMesh, FVector(1233, 31, 104));
			Large->MeasureLargeGapCm();
			TestNotNull(TEXT("Off-center load protects its support"), Large->LargeSkipReason);
			// Moving the support down takes the gap past the cap but within report range.
			Floor->SetMobility(EComponentMobility::Movable);
			Floor->SetWorldLocation(FVector(1200, 0, -24.7));
			TestNearlyEqual(TEXT("Wide gap remains measurable"), Large->MeasureLargeGapCm().Get(-1.0), 53.0, 0.05);
			TestTrue(TEXT("A 53 cm gap is report-only"), Large->LargeSkipReason &&
				FString(Large->LargeSkipReason) == TEXT("past limit"));
		}
		else
		{
			AddError(TEXT("Outdoor camp pot did not attach"));
		}
	}
	if (GroundMesh && TableMesh && CupMesh)
	{
		AActor* Bench = SpawnBenchOverRidge(*World, *GroundMesh, *TableMesh, *CupMesh);
		UAcRestingPropSettleComponent::AttachOutdoor(*Bench, 0x02000120);
		UAcRestingPropSettleComponent* Settle = Bench->FindComponentByClass<UAcRestingPropSettleComponent>();
		if (TestNotNull(TEXT("Bench over a ridge"), Settle))
		{
			TestNearlyEqual(TEXT("Feet straddle the ridge"), Settle->MeasureLargeGapCm().Get(-1.0), 25.0, 0.05);
			TestNull(TEXT("No contact in open space"), Settle->LargeSkipReason);
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLanternSettleTest,
	"Mattekar.Rendering.Presentation.LanternSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLanternSettleTest::RunTest(const FString& Parameters)
{
	// #10305: WallLantern (60.4 cm, hidden root, visible CastShadow=false MattekarLampHousing parts)
	// settles onto a barrel or table with its attached point light, while high hanging copies (> 12 cm),
	// ironwork-held copies (HoldLantern), and non-lantern wall sconces (0x020001EB) stay put.
	UStaticMesh* BarrelMesh = CreateSettleTestBox(FVector3f(-35, -35, 0), FVector3f(35, 35, 102.4f));
	UStaticMesh* LanternMesh = CreateSettleTestBox(FVector3f(-17, -19, -55.9f), FVector3f(17, 19, 4.5f));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), BarrelMesh) || !LanternMesh || !TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Barrel = SpawnSettleTestMesh(*World, *BarrelMesh, FVector(2400, 0, 0));
	AActor* ShellActor = Barrel->GetOwner();
	// Standing lantern 4.6 cm above barrel (mirrors cell 0x01F701F0)
	UStaticMeshComponent* StandingRoot = SpawnSettleTestMesh(*World, *LanternMesh, FVector(2400, 0, 162.9));
	AActor* StandingActor = StandingRoot->GetOwner();
	UAcAuthoredPropComponent::Attach(*StandingRoot, 0x020001BC);
	StandingRoot->SetVisibility(false);
	UStaticMeshComponent* Housing = NewObject<UStaticMeshComponent>(StandingActor);
	Housing->SetupAttachment(StandingRoot);
	Housing->SetStaticMesh(LanternMesh);
	Housing->SetCastShadow(false);
	Housing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Housing->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
	Housing->ComponentTags.Add(TEXT("MattekarLampGlow"));
	Housing->ComponentTags.Add(TEXT("MattekarLampHousing"));
	Housing->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(StandingActor);
	Light->SetupAttachment(StandingRoot);
	Light->SetRelativeLocation(FVector(0, 0, -25.0));
	Light->RegisterComponent();

	// Held lantern on a wall bracket (must NOT attach or drop)
	UStaticMeshComponent* HeldRoot = SpawnSettleTestMesh(*World, *LanternMesh, FVector(2600, 0, 162.9));
	AActor* HeldActor = HeldRoot->GetOwner();
	UAcAuthoredPropComponent::Attach(*HeldRoot, 0x020001BC);
	UAcAuthoredPropComponent::HoldLantern(*HeldRoot, EAcLanternFixing::Bracket, HeldRoot->GetComponentTransform());

	// Hanging unheld lantern 80 cm above floor (no support within drop/report limit -> stays put)
	UStaticMeshComponent* HighRoot = SpawnSettleTestMesh(*World, *LanternMesh, FVector(2800, 0, 180.0));
	AActor* HighActor = HighRoot->GetOwner();
	UAcAuthoredPropComponent::Attach(*HighRoot, 0x020001BD);

	// Wall sconce of the same 60.4 cm height (not ERole::WallLantern -> must NOT attach)
	UStaticMeshComponent* SconceRoot = SpawnSettleTestMesh(*World, *LanternMesh, FVector(3000, 0, 162.9));
	AActor* SconceActor = SconceRoot->GetOwner();
	UAcAuthoredPropComponent::Attach(*SconceRoot, 0x020001EB);

	const TArray<TWeakObjectPtr<AActor>> LanternActors = {StandingActor, HeldActor, HighActor, SconceActor};
	UAcRestingPropSettleComponent::AttachCell(*ShellActor, LanternActors);

	UAcRestingPropSettleComponent* StandingSettle = StandingActor->FindComponentByClass<UAcRestingPropSettleComponent>();
	if (TestNotNull(TEXT("Unheld WallLantern attaches past 50 cm cap (#10305)"), StandingSettle))
	{
		TestNearlyEqual(TEXT("Standing WallLantern measures gap from MattekarLampHousing parts"),
			StandingSettle->MeasureGapCm().Get(-1.0), 4.6, 0.05);
		StandingSettle->Apply(-4.6);
		TestNearlyEqual(TEXT("Standing WallLantern settles onto barrel"),
			StandingRoot->GetComponentLocation().Z, 158.3, 0.05);
		TestNearlyEqual(TEXT("Lantern point light moves with its housing"),
			Light->GetComponentLocation().Z, 133.3, 0.05);
	}
	TestNull(TEXT("Bracket-held WallLantern never attaches to prop settle"),
		HeldActor->FindComponentByClass<UAcRestingPropSettleComponent>());
	if (UAcRestingPropSettleComponent* HighSettle = HighActor->FindComponentByClass<UAcRestingPropSettleComponent>())
	{
		TestFalse(TEXT("High hanging WallLantern with no support below stays put"),
			HighSettle->MeasureGapCm().IsSet());
	}
	TestNull(TEXT("Non-lantern wall sconce 0x020001EB stays excluded"),
		SconceActor->FindComponentByClass<UAcRestingPropSettleComponent>());

	// Late authored-part load & wake path (#10305): expire the settle window BEFORE the saved 0x020001BC
	// WallLantern parts load, then drive the real UAcAuthoredPropComponent::Present() -> LoadParts()
	// (which tags MattekarLampHousing) -> WakeOwner() -> StepSettle() end-to-end.
	SpawnSettleTestMesh(*World, *BarrelMesh, FVector(2400, 140, 0));
	UStaticMeshComponent* LateRoot = SpawnSettleTestMesh(*World, *LanternMesh, FVector(2400, 140, 162.9));
	AActor* LateActor = LateRoot->GetOwner();
	UPointLightComponent* LateLight = NewObject<UPointLightComponent>(LateActor);
	LateLight->SetupAttachment(LateRoot);
	LateLight->SetRelativeLocation(FVector(0, 0, -25.0));
	LateLight->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*LateRoot, 0x020001BC);
	UAcRestingPropSettleComponent::AttachCell(*ShellActor, {LateActor});
	UAcAuthoredPropComponent* LateProp = LateActor->FindComponentByClass<UAcAuthoredPropComponent>();
	UAcRestingPropSettleComponent* LateSettle = LateActor->FindComponentByClass<UAcRestingPropSettleComponent>();
	if (TestNotNull(TEXT("Late WallLantern carries authored prop"), LateProp) &&
		TestNotNull(TEXT("Late WallLantern attaches prop settle"), LateSettle))
	{
		constexpr uint8 Remastered = static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
		LateSettle->bObserved = true;
		LateSettle->ObservedWorldArt = Remastered;
		LateSettle->SettleUntilSeconds = World->GetTimeSeconds() - 1.0;
		LateSettle->StepSettle(Remastered);
		TestNearlyEqual(TEXT("Expired settle window leaves late lantern unmoved before Present"),
			LateRoot->GetComponentLocation().Z, 162.9, 0.05);

		LateProp->PrepareAssets();
		FlushAsyncLoading();
		LateProp->Present(0.016f, true, false);

		int32 HousingTagged = 0;
		for (const UStaticMeshComponent* Part : LateProp->Parts)
		{
			if (Part && Part->ComponentHasTag(TEXT("MattekarLampHousing")))
			{
				++HousingTagged;
			}
		}
		TestTrue(TEXT("Production LoadParts tags WallLantern housing parts with MattekarLampHousing"),
			HousingTagged > 0);
		TestFalse(TEXT("Production Present hides the retail root mesh"), LateRoot->IsVisible());
		TestTrue(TEXT("First WallLantern Present wakes an expired settle window"),
			LateSettle->SettleUntilSeconds > World->GetTimeSeconds());

		const double LightZBeforeSettle = LateLight->GetComponentLocation().Z;
		LateSettle->StepSettle(Remastered);
		TestTrue(TEXT("Woken settle remeasures from production MattekarLampHousing parts"),
			LateSettle->LastGapCm.IsSet());
		const double ExpectedGap = LateSettle->LastGapCm.Get(0.0);
		TestTrue(TEXT("Late WallLantern drops onto the barrel after Present wakes settle"),
			ExpectedGap > 0.5 && LateSettle->AppliedLiftCm < -0.5);
		TestNearlyEqual(TEXT("Late WallLantern root moves by the measured gap"),
			LateRoot->GetComponentLocation().Z, 162.9 - ExpectedGap, 0.1);
		TestNearlyEqual(TEXT("Late WallLantern light follows its housing"),
			LateLight->GetComponentLocation().Z, LightZBeforeSettle - ExpectedGap, 0.1);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundItemSettleTest,
	"Mattekar.Rendering.Presentation.GroundItemSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundItemSettleTest::RunTest(const FString& Parameters)
{
	// #10202: a coin pile's ball of 10 cm around its base holds it 10 cm over a floor, a slope and a table.
	UStaticMesh* Slab = CreateSettleTestBox(FVector3f(-200, -200, -10), FVector3f(200, 200, 0));
	UStaticMesh* Coins = CreateSettleTestBox(FVector3f(-10, -10, 0), FVector3f(10, 10, 4));
	UStaticMesh* Table = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 75));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), Slab) || !Coins || !Table || !TestNotNull(TEXT("A test world"), World))
	{
		return false;
	}
	SpawnSettleTestMesh(*World, *Slab, FVector::ZeroVector);
	UStaticMeshComponent* Slope = SpawnSettleTestMesh(*World, *Slab, FVector(1000, 0, 0));
	Slope->SetMobility(EComponentMobility::Movable);
	Slope->SetWorldRotation(FRotator(20, 0, 0));
	SpawnSettleTestMesh(*World, *Table, FVector(100, 100, 0));
	UStaticMeshComponent* Pile = SpawnSettleTestMesh(*World, *Coins, FVector(0, 0, 3000));
	const AActor& Item = *Pile->GetOwner();
	const FBox Drawn = AcGroundItemSettle::FindDrawnBox(Item);
	TestTrue(TEXT("What it draws, in its own frame"), Drawn.Equals(FBox(FVector(-10, -10, 0), FVector(10, 10, 4)), 0.01));
	static constexpr double Ball = 10.0;
	const auto Drop = [&](const FVector& At, TOptional<double> Reach = Ball, bool bFalling = false, double Yaw = 0.0)
	{
		return AcGroundItemSettle::MeasureDrop(Item, Drawn, FTransform(FRotator(0, Yaw, 0), At), Reach, bFalling);
	};
	TestNearlyEqual(TEXT("On the floor"), Drop(FVector(0, 0, 10)), 10.0, 0.05);
	TestNearlyEqual(TEXT("turned"), Drop(FVector(0, 0, 10), Ball, false, 30.0), 10.0, 0.05);
	TestNearlyEqual(TEXT("On the table"), Drop(FVector(100, 100, 85)), 10.0, 0.05);
	TestEqual(TEXT("Lying already"), Drop(FVector(0, 0, 0), 0.0), 0.0);
	TestEqual(TEXT("Sunk in stays"), Drop(FVector(0, 0, -3), -3.0), 0.0);
	TestEqual(TEXT("Put up high stays"), Drop(FVector(0, 0, 60)), 0.0);
	TestNearlyEqual(TEXT("No further than its ball holds it up"), Drop(FVector(0, 0, 10), 4.0), 4.0, 0.05);
	TestEqual(TEXT("A ball past the limit leaves it"), Drop(FVector(0, 0, 10), 15.0), 0.0);
	TestNearlyEqual(TEXT("With no ball of its own the gap decides"), Drop(FVector(0, 0, 6), {}), 6.0, 0.05);
	TestNearlyEqual(TEXT("Falling, it is down by as much as on the ground"), Drop(FVector(0, 0, 60), Ball, true), 10.0, 0.05);
	TestNearlyEqual(TEXT("and does not jump where it lands"), Drop(FVector(0, 0, 10.5), Ball, true), 10.0, 0.05);

	// A ball that sits 6 cm over its item's origin reaches less far under it, but only while the item stands upright.
	const FSphere HighBall(FVector(0, 0, 6), 10.0);
	const auto Reach = [&](const FRotator& Turn, double Scale)
	{
		return AcGroundItemSettle::MeasureBallReach(MakeArrayView(&HighBall, 1), FTransform(Turn, FVector(5, 5, 50), FVector(Scale))).Get(-1.0);
	};
	TestNearlyEqual(TEXT("Its ball's reach upright"), Reach(FRotator::ZeroRotator, 1.0), 4.0, 0.01);
	TestNearlyEqual(TEXT("on its side"), Reach(FRotator(90, 0, 0), 1.0), 10.0, 0.01);
	TestNearlyEqual(TEXT("upside down at half size"), Reach(FRotator(180, 0, 0), 0.5), 8.0, 0.01);
	TestFalse(TEXT("No ball, no reach"), AcGroundItemSettle::MeasureBallReach({}, FTransform::Identity).IsSet());

	// The slope rises along X: its uphill side touches first, and nothing of it goes into the slope there.
	const double Rise = FMath::Tan(FMath::DegreesToRadians(20.0));
	const double OnSlope = Drop(FVector(1000, 0, Ball / FMath::Cos(FMath::DegreesToRadians(20.0))));
	TestTrue(TEXT("On a slope it goes down"), OnSlope > 5.0);
	TestTrue(TEXT("to its first contact"), OnSlope <= Ball / FMath::Cos(FMath::DegreesToRadians(20.0)) - 6.9 * Rise);

	// Another item right under it: they lie in one another, as the client has them.
	UStaticMeshComponent* Other = SpawnSettleTestMesh(*World, *Coins, FVector(0, 0, 0));
	TestNearlyEqual(TEXT("A fixture under it holds it"), Drop(FVector(0, 0, 10)), 6.0, 0.05);
	Other->GetOwner()->Tags.Add(AcGroundItemSettle::LooseItemTag);
	TestNearlyEqual(TEXT("another loose item does not"), Drop(FVector(0, 0, 10)), 10.0, 0.05);
	World->DestroyWorld(false);
	return true;
}
#endif
