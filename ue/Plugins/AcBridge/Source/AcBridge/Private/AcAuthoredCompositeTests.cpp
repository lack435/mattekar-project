#include "AcAuthoredCompositeComponent.h"
#include "AcChestFinish.h"

#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcObjectMirrorInternal.h"
#include "AcPartFollowerComponent.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredCompositeTest, "Mattekar.Rendering.AuthoredProps.CompositeParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4467: a roleless composite Setup draws part by part, each part with a kit presenting it as a bare-part placement.
bool FAcAuthoredCompositeTest::RunTest(const FString& Parameters)
{
	auto MakePart = [](uint32 Gfx, const FVector3f& Location, const FVector3f& Scale)
	{
		FAcRuntimeRigidPart Part;
		Part.GfxId = Gfx;
		Part.Scale = Scale;
		Part.BindTransform = FTransform3f(FQuat4f(FVector3f::UpVector, .5f), Location);
		return Part;
	};
	FAcRuntimeRigidRigData Table;
	Table.SetupId = 0x02000FFE;
	// The food table's own parts: its rectangular table, the one part with no kit, a cheese wheel at 0.626.
	Table.Parts.Add(MakePart(0x010006BA, FVector3f(10, 0, 0), FVector3f(1.f)));
	Table.Parts.Add(MakePart(0x01002881, FVector3f(0, 20, 0), FVector3f(1.f)));
	Table.Parts.Add(MakePart(0x010006DF, FVector3f(0, 0, 30), FVector3f(.626f)));
	TestTrue(TEXT("A table with a kit part splits"), UAcAuthoredCompositeComponent::HasRoledPart(Table));
	FAcRuntimeRigidRigData Unroled;
	Unroled.Parts.Add(MakePart(0x01002881, FVector3f::ZeroVector, FVector3f(1.f)));
	TestFalse(TEXT("A table of kitless parts stays merged"), UAcAuthoredCompositeComponent::HasRoledPart(Unroled));

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Cube);
	Source->RegisterComponent();
	auto* Composite = NewObject<UAcAuthoredCompositeComponent>(Actor);
	Composite->Source = Source;
	Composite->SetupId = Table.SetupId;
	Actor->AddInstanceComponent(Composite);
	Composite->RegisterComponent();
	UStaticMesh* const Meshes[] = {Cube, Cube, Cube};
	Composite->BuildFrom(Table, Meshes);

	if (TestEqual(TEXT("One mesh per drawn part"), Composite->PartMeshes.Num(), 3))
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const UStaticMeshComponent* Part = Composite->PartMeshes[Index];
			const FAcRuntimeRigidPart& Retail = Table.Parts[Index];
			TestTrue(TEXT("A part stands at its canonical frame"), Part->GetRelativeTransform().Equals(FTransform(
				FQuat(Retail.BindTransform.GetRotation()), FVector(Retail.BindTransform.GetTranslation()), FVector(Retail.Scale)), 1e-3));
			TestEqual(TEXT("A part only draws"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestTrue(TEXT("A part follows the source"), Part->GetAttachParent() == Source);
		}
	}
	TArray<uint32> Presented;
	TInlineComponentArray<UAcAuthoredPropComponent*> Presenters(Actor);
	for (const UAcAuthoredPropComponent* Presenter : Presenters)
	{
		const int32 Index = Composite->PartMeshes.IndexOfByPredicate([Presenter](const TObjectPtr<UStaticMeshComponent>& Part)
			{ return Part.Get() == Presenter->GetSource(); });
		if (Index != INDEX_NONE) { Presented.Add(Composite->PartGfx[Index]); }
	}
	Presented.Sort();
	TestEqual(TEXT("The kit parts present as bare parts; the kitless part stays retail"), Presented,
		TArray<uint32>({0x010006BA, 0x010006DF}));

	auto PresenterCount = [Actor]()
	{
		TInlineComponentArray<UAcAuthoredPropComponent*> Remaining(Actor);
		return Remaining.Num();
	};
	Composite->Present(true);
	TestFalse(TEXT("Remastered hides the merged mesh"), Source->IsVisible());
	TestTrue(TEXT("The hidden merged mesh stays the camera body"), Source->ComponentHasTag(AcUtil::CameraProxyTag));
	TestFalse(TEXT("Remastered draws the parts"), Composite->PartMeshes[1]->bHiddenInGame);

	// Classic tears the split down, so no part's presenter can draw its part over the merged mesh again.
	Composite->Present(false);
	TestTrue(TEXT("Classic shows the merged mesh again"), Source->IsVisible());
	TestTrue(TEXT("Classic drops the parts"), Composite->PartMeshes.IsEmpty());
	TestEqual(TEXT("Classic drops the parts' presenters"), PresenterCount(), 0);

	// The object mirror hides a no-draw object itself, once, when the flag changes; the split must not show it.
	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	Source->SetVisibility(false);
	UAcAuthoredCompositeComponent::Attach(*Source, Table.SetupId, true, true, nullptr);
	Composite->Present(true);
	TestFalse(TEXT("A no-draw object stays hidden"), Source->IsVisible());
	TestTrue(TEXT("A no-draw object drops its parts"), Composite->PartMeshes.IsEmpty());
	Source->SetVisibility(true);
	UAcAuthoredCompositeComponent::Attach(*Source, Table.SetupId, true, false, nullptr);
	// The same when the object's Setup changes in the same frame as its no-draw flag.
	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	Source->SetVisibility(false);
	UAcAuthoredCompositeComponent::Attach(*Source, 0x02001666, true, true, nullptr);
	TestFalse(TEXT("A new Setup arriving no-draw stays hidden"), Source->IsVisible());
	TestTrue(TEXT("A new Setup drops the old parts"), Composite->PartMeshes.IsEmpty());
	Source->SetVisibility(true);
	UAcAuthoredCompositeComponent::Attach(*Source, Table.SetupId, true, false, nullptr);

	// A Setup another presenter owns whole (Cragstone's watchtower railing) goes back to that owner.
	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	Composite->SetupId = 0x020003B5;
	Composite->Present(true);
	TestTrue(TEXT("An owned Setup tears the split down"), Composite->PartMeshes.IsEmpty() && Source->IsVisible());
	TestEqual(TEXT("Its part presenters go with it"), PresenterCount(), 0);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

// A two-part chest rig: Part00 the body, Part01 the lid.
static USkeletalMesh* BuildChestRig(FString& OutError)
{
	FAcRuntimeSkeletalMeshData Data{};
	for (const TCHAR* Name : {TEXT("Root"), TEXT("Part00"), TEXT("Part01")})
	{
		FAcRuntimeSkeletalBone Bone{};
		Bone.Name = Name;
		Bone.ParentIndex = Data.Bones.IsEmpty() ? INDEX_NONE : 0;
		Data.Bones.Add(Bone);
	}
	for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(10, 0, 0), FVector3f(0, 10, 0)})
	{
		FAcRuntimeSkinnedVertex Vertex{};
		Vertex.Position = Position;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	return FAcRuntimeSkeletalMesh::Build(Data, Skeleton, OutError);
}

// A chest Setup's part table: the given body over the forged kit's lid.
static FAcRuntimeRigidRigData ChestParts(uint32 SetupId, uint32 BodyGfx)
{
	FAcRuntimeRigidRigData Table;
	Table.SetupId = SetupId;
	for (const uint32 Gfx : {BodyGfx, 0x01000592u})
	{
		FAcRuntimeRigidPart Part;
		Part.GfxId = Gfx;
		Part.Scale = FVector3f(Gfx == 0x01000592u ? .9f : 1.f);
		Part.BindTransform = FTransform3f(FQuat4f::Identity, FVector3f(0, 0, Gfx == 0x01000592u ? 40.f : 30.f));
		Table.Parts.Add(Part);
	}
	return Table;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredRiggedCompositeTest, "Mattekar.Rendering.AuthoredProps.RiggedCompositeParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4475: a roleless composite on its runtime rig (a server chest) draws its kit parts on their bones.
bool FAcAuthoredRiggedCompositeTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("The common server chest is an ordinary composite"), AcAuthoredProp::Role(0x0200007C),
		AcAuthoredProp::ERole::None);
	FString Error;
	USkeletalMesh* RigMesh = BuildChestRig(Error);
	if (!TestNotNull(*FString::Printf(TEXT("Chest rig builds %s"), *Error), RigMesh))
	{
		return false;
	}
	const FAcRuntimeRigidRigData RunedChest = ChestParts(0x02000E4F, 0x01002C77u);
	// Exercise a partial kit as well, with an unroled body in the same frame.
	const FAcRuntimeRigidRigData Table = ChestParts(RunedChest.SetupId, 0x01002881u);

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Rig = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Rig);
	Rig->SetSkeletalMeshAsset(RigMesh);
	Rig->RegisterComponent();
	auto* Composite = NewObject<UAcAuthoredCompositeComponent>(Actor);
	Composite->Source = Rig;
	Composite->SetupId = Table.SetupId;
	Actor->AddInstanceComponent(Composite);
	Composite->RegisterComponent();
	UStaticMesh* const Meshes[] = {Cube, Cube};
	Composite->BuildFrom(RunedChest, Meshes);
	Composite->Present(true);
	if (TestEqual(TEXT("The runed chest replaces both retail parts"), Composite->PartMeshes.Num(), 2))
	{
		TestEqual(TEXT("The carrying frame rides the body bone"), Composite->PartMeshes[0]->GetAttachSocketName(), FName(TEXT("Part00")));
		TestTrue(TEXT("The retail body is hidden beneath the carrying frame"), Rig->IsBoneHiddenByName(TEXT("Part00")));
	}
	Composite->Present(false);
	TestFalse(TEXT("Classic restores the runed body"), Rig->IsBoneHiddenByName(TEXT("Part00")));
	Composite->BuildFrom(Table, Meshes);

	if (!TestEqual(TEXT("Only the kit part leaves the rig"), Composite->PartMeshes.Num(), 1))
	{
		World->DestroyWorld(false);
		return false;
	}
	const UStaticMeshComponent* Lid = Composite->PartMeshes[0];
	TestEqual(TEXT("The lid draws its own GfxObj"), Composite->PartGfx[0], 0x01000592u);
	TestTrue(TEXT("The lid rides its bone"), Lid->GetAttachParent() == Rig && Lid->GetAttachSocketName() == TEXT("Part01"));
	TestTrue(TEXT("The bone carries the frame; the part keeps its scale"),
		Lid->GetRelativeTransform().Equals(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(.9f)), 1e-3));
	TInlineComponentArray<UAcAuthoredPropComponent*> Presenters(Actor);
	TestTrue(TEXT("The lid presents as a bare part"), Presenters.Num() == 1 && Presenters[0]->GetSource() == Lid);

	// The mirror's rigs refresh only when drawn (ResetPartComposition).
	Rig->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	const FBoneIndexType LidBone = FBoneIndexType(Rig->GetBoneIndex(TEXT("Part01")));
	// A resting chest is held still by the character presentation domain and never refreshes its own bones (#3816).
	Rig->bNoSkeletonUpdate = true;
	TestEqual(TEXT("The rig draws its retail lid before the split"), Rig->GetBoneVisibilityStates()[LidBone], uint8(BVS_Visible));
	Composite->Present(true);
	TestTrue(TEXT("Remastered collapses the lid's retail bone"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	// The hide is written to the rig's editable buffer; the renderer reads the other until a bone refresh flips them.
	// A still rig would draw its retail lid inside the kit's until something moved it.
	TestEqual(TEXT("A still rig draws the collapsed lid at once"), Rig->GetBoneVisibilityStates()[LidBone],
		uint8(BVS_ExplicitlyHidden));
	Rig->bNoSkeletonUpdate = false;
	// #4481: a collapsed bone must still animate, or the lid kit riding it never opens. The engine rebuilds the
	// evaluated set on the next refresh after a hide.
	Rig->RecalcRequiredBones(Rig->GetPredictedLODLevel());
	TestTrue(TEXT("The collapsed lid bone is still evaluated"), Rig->RequiredBones.Contains(LidBone));
	// Composition resets the rig's tick option when it recomposes; the split takes the bone back.
	Rig->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Rig->RecalcRequiredBones(Rig->GetPredictedLODLevel());
	TestFalse(TEXT("A recomposed rig drops the hidden bone"), Rig->RequiredBones.Contains(LidBone));
	Composite->Present(true);
	TestTrue(TEXT("The split evaluates the lid bone again"), Rig->RequiredBones.Contains(LidBone));
	TestFalse(TEXT("The kitless body stays on the rig"), Rig->IsBoneHiddenByName(TEXT("Part00")));
	TestTrue(TEXT("The rig itself stays drawn"), Rig->IsVisible());
	TestFalse(TEXT("Remastered draws the lid part"), Lid->bHiddenInGame);
	// Composition shows every bone again when it recomposes the rig.
	Rig->UnHideBoneByName(TEXT("Part01"));
	Composite->Present(true);
	TestTrue(TEXT("The lid's bone collapses again after a recompose"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	Rig->SetVisibility(false);
	Composite->Present(true);
	TestTrue(TEXT("A hidden rig hides its parts"), Lid->bHiddenInGame);
	Rig->SetVisibility(true);

	// A rig the server re-parts draws a follower the part table does not know: it keeps its own parts.
	UAcPartFollowerComponent* Follower = NewObject<UAcPartFollowerComponent>(Actor);
	Follower->SetupAttachment(Rig, TEXT("Part00"));
	Follower->RegisterComponent();
	Composite->Present(true);
	TestTrue(TEXT("A re-parted rig drops the split"), Composite->PartMeshes.IsEmpty());
	TestFalse(TEXT("A re-parted rig shows its bones again"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	Follower->DestroyComponent();
	// A swap on the kit part itself: composition hid that bone for its follower, and it stays hidden.
	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	Follower = NewObject<UAcPartFollowerComponent>(Actor);
	Follower->SetupAttachment(Rig, TEXT("Part01"));
	Follower->RegisterComponent();
	Composite->Present(true);
	TestTrue(TEXT("A swapped kit part drops the split"), Composite->PartMeshes.IsEmpty());
	TestTrue(TEXT("The swap's follower keeps its bone hidden"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	Follower->DestroyComponent();
	// Composition clears its swap: the bone shows, but the rig keeps refreshing every bone (an unequip does not reset
	// the option), so the split still owes the rig its original option.
	Rig->UnHideBoneByName(TEXT("Part01"));
	TestEqual(TEXT("Followers keep the rig refreshing every bone"), Rig->VisibilityBasedAnimTickOption,
		EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones);
	// Classic before the split is rebuilt still gives the rig its option back.
	Composite->Present(false);
	TestEqual(TEXT("An idle split still restores the tick option"), Rig->VisibilityBasedAnimTickOption,
		EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered);

	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	Composite->Present(false);
	TestTrue(TEXT("Classic drops the parts"), Composite->PartMeshes.IsEmpty());
	TestFalse(TEXT("Classic shows the retail lid"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	TestEqual(TEXT("Classic gives the rig back its tick option"), Rig->VisibilityBasedAnimTickOption,
		EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered);
	TInlineComponentArray<UAcAuthoredPropComponent*> Remaining(Actor);
	TestEqual(TEXT("Classic drops the lid's presenter"), Remaining.Num(), 0);

	// A fixture the mirror later finds is a creature ends its split.
	Composite->BuildFrom(Table, Meshes);
	Composite->Present(true);
	UAcAuthoredCompositeComponent::Release(*Rig);
	TestFalse(TEXT("A released rig shows its bones"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	TInlineComponentArray<UAcAuthoredCompositeComponent*> Released(Actor);
	TestEqual(TEXT("A released rig drops its composite"), Released.Num(), 0);
	TInlineComponentArray<UAcAuthoredPropComponent*> ReleasedPresenters(Actor);
	TestEqual(TEXT("A released rig drops the lid's presenter"), ReleasedPresenters.Num(), 0);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRecoloredChestCompositeTest, "Mattekar.Rendering.AuthoredProps.RecoloredChestComposite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Plain and surveyed chest finishes retain their authored body and lid. An unknown recolor releases the rig.
bool FAcRecoloredChestCompositeTest::RunTest(const FString& Parameters)
{
	FString Error;
	USkeletalMesh* RigMesh = BuildChestRig(Error);
	if (!TestNotNull(*FString::Printf(TEXT("Chest rig builds %s"), *Error), RigMesh))
	{
		return false;
	}
	// The common chest 0x0200007C: the forged kit's body and lid.
	const FAcRuntimeRigidRigData Table = ChestParts(0x0200007C, 0x0100058Fu);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* Rig = Actor->GetSkeletalMeshComponent();
	Rig->SetSkeletalMeshAsset(RigMesh);
	auto* Composite = NewObject<UAcAuthoredCompositeComponent>(Actor);
	Composite->Source = Rig;
	Composite->SetupId = Table.SetupId;
	Composite->bResting = true;
	Actor->AddInstanceComponent(Composite);
	Composite->RegisterComponent();
	UStaticMesh* const Meshes[] = {Cube, Cube};
	Composite->BuildFrom(Table, Meshes);

	AcObject Chest{};
	Chest.object_id = 0x80000001;
	Chest.setup_id = Table.SetupId;
	AttachAnimatedFixture(*Actor, Chest, false, false);
	Composite->Present(true);
	TestEqual(TEXT("A plain chest draws both kit parts"), Composite->PartMeshes.Num(), 2);
	TestTrue(TEXT("Its retail lid bone is collapsed"), Rig->IsBoneHiddenByName(TEXT("Part01")));

	// The release is immediate: the composite ticks only four times a second.
	AttachAnimatedFixture(*Actor, Chest, false, true);
	TestTrue(TEXT("A recoloured chest drops the split"), Composite->PartMeshes.IsEmpty());
	TestFalse(TEXT("Its rig draws the retail body"), Rig->IsBoneHiddenByName(TEXT("Part00")));
	TestFalse(TEXT("Its rig draws the retail lid"), Rig->IsBoneHiddenByName(TEXT("Part01")));
	TInlineComponentArray<UAcAuthoredPropComponent*> Presenters(Actor);
	TestEqual(TEXT("No kit presenter remains"), Presenters.Num(), 0);
	Composite->Present(true);
	TestTrue(TEXT("Its next tick keeps the rig whole"), Composite->PartMeshes.IsEmpty());

	auto Frame = MakeUnique<AcBridgeFrame>();
	Frame->header.override_count = 3;
	Frame->overrides[0] = {Chest.object_id, 0x05000A70, 0x05001EB7};
	Frame->overrides[1] = {Chest.object_id, 0x05000A6E, 0x05001EB9};
	Frame->overrides[2] = {Chest.object_id, 0x05000A6F, 0x05001EB8};
	Chest.weenie_class_id = 15843;
	TestEqual(TEXT("White and gold rewards chest"), AcChestFinish::Find(Chest, *Frame), FName(TEXT("rewards")));
	Chest.weenie_class_id = 87392;
	const FName Finish = AcChestFinish::Find(Chest, *Frame);
	TestEqual(TEXT("Bonecrunch retains its palette on the same remap"), Finish, FName(TEXT("bonecrunch")));
	AttachAnimatedFixture(*Actor, Chest, false, true, Finish);
	TestTrue(TEXT("A supported recolor admits its native hinge"), Composite->bResting);
	Frame->overrides[1].object_id++;
	TestTrue(TEXT("An incomplete remap stays native"), AcChestFinish::Find(Chest, *Frame).IsNone());
	TestEqual(TEXT("A previously seen remap survives a missing slot"), AcChestFinish::Find(Chest, *Frame, Finish), Finish);
	Frame->header.override_count = 0;
	Composite->BuildFrom(Table, Meshes);
	AttachAnimatedFixture(*Actor, Chest, false, true, AcChestFinish::Find(Chest, *Frame, Finish));
	TestEqual(TEXT("A frame with no overrides keeps the split"), Composite->PartMeshes.Num(), 2);
	Frame->header.override_count = 1;
	Frame->overrides[0].new_tex++;
	TestTrue(TEXT("A conflicting override releases the old finish"), AcChestFinish::Find(Chest, *Frame, Finish).IsNone());

	// The Forbidden Chest (#4948): its own Setup on copies of both parts, recoloured by its palette rather than by
	// texture remaps, keeps both kit parts in its own finish.
	FAcRuntimeRigidRigData Forbidden = ChestParts(AcChestFinish::ForbiddenChestSetup, 0x01003268u);
	Forbidden.Parts[1].GfxId = 0x01003267u;
	TestTrue(TEXT("Its part copies have kits"), UAcAuthoredCompositeComponent::HasRoledPart(Forbidden));
	AcObject ForbiddenChest{};
	AcObject Filigree{};
	Filigree.setup_id = 0x02000F7A;
	Filigree.weenie_class_id = 40930;
	const FName Teal = AcChestFinish::Reconcile(Filigree, nullptr, false, NAME_None);
	TestEqual(TEXT("The Embossed Chest keeps the teal fittings"), Teal, FName(TEXT("filigree")));
	Filigree.weenie_class_id = 28047;
	const FName Gold = AcChestFinish::Reconcile(Filigree, Frame.Get(), true, Teal);
	TestEqual(TEXT("The Ornate Chest uses the gold ornament"), Gold, FName(TEXT("filigree_gold")));
	TestEqual(TEXT("Both palettes share lid geometry"), AcChestFinish::MeshPath(Gold, true), AcChestFinish::MeshPath(Teal, true));
	TestEqual(TEXT("Gold replaces only the ornament"), AcChestFinish::SlotMaterials(Gold).Num(), 1);
	Filigree.setup_id = 0x0200169B;
	TestEqual(TEXT("The reliquary takes its own body and lid"), AcChestFinish::Reconcile(Filigree, nullptr, false, Gold),
		FName(TEXT("reliquary")));
	ForbiddenChest.object_id = 0x80000002;
	ForbiddenChest.setup_id = Forbidden.SetupId;
	Frame->header.override_count = 0;
	// The mirror's first pass, before the palette's recolour is latched, already takes the finish.
	const FName ForbiddenFinish = AcChestFinish::Reconcile(ForbiddenChest, Frame.Get(), false, NAME_None);
	TestEqual(TEXT("The Forbidden Chest has its own finish before its recolour latches"), ForbiddenFinish,
		FName(TEXT("forbidden")));
	// Retail draws it as the golden casino chest recoloured, so it takes the casino's pieces, sun and all.
	TestTrue(TEXT("Its finish draws the casino's pieces"), AcChestFinish::MeshPath(ForbiddenFinish, true).Contains(
		TEXT("SM_chest_casino_lid")));
	TestEqual(TEXT("It recolours the casino's gilt and brass slots and darkens its lining"),
		AcChestFinish::SlotMaterials(ForbiddenFinish).Num(), 5);
	TestTrue(TEXT("Its stained lining reserves the hinge channel"), AcChestFinish::HasStainedSlots(ForbiddenFinish));
	TestTrue(TEXT("The casino itself draws as authored"), AcChestFinish::SlotMaterials(TEXT("casino")).IsEmpty());
	TestEqual(TEXT("A latched recolour keeps it"), AcChestFinish::Reconcile(ForbiddenChest, Frame.Get(), true,
		ForbiddenFinish), ForbiddenFinish);
	TestTrue(TEXT("An unrecoloured common chest takes no finish"),
		AcChestFinish::Reconcile(Chest, Frame.Get(), false, NAME_None).IsNone());
	// A Setup change resets the finish, and that first pass can run with no frame.
	TestEqual(TEXT("A frameless first pass still takes its finish"),
		AcChestFinish::Reconcile(ForbiddenChest, nullptr, false, NAME_None), ForbiddenFinish);
	TestEqual(TEXT("A frameless pass keeps a recoloured chest's finish"),
		AcChestFinish::Reconcile(Chest, nullptr, true, FName(TEXT("rewards"))), FName(TEXT("rewards")));
	ASkeletalMeshActor* ForbiddenActor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* ForbiddenRig = ForbiddenActor->GetSkeletalMeshComponent();
	ForbiddenRig->SetSkeletalMeshAsset(RigMesh);
	auto* ForbiddenComposite = NewObject<UAcAuthoredCompositeComponent>(ForbiddenActor);
	ForbiddenComposite->Source = ForbiddenRig;
	ForbiddenComposite->SetupId = Forbidden.SetupId;
	ForbiddenComposite->bResting = true;
	ForbiddenActor->AddInstanceComponent(ForbiddenComposite);
	ForbiddenComposite->RegisterComponent();
	// A new finish restarts the split, so the part table is built after it, as the mirror's next pass does.
	AttachAnimatedFixture(*ForbiddenActor, ForbiddenChest, false, false, ForbiddenFinish);
	ForbiddenComposite->BuildFrom(Forbidden, Meshes);
	ForbiddenComposite->Present(true);
	TestEqual(TEXT("Its first pass draws its own finish, not the plain one"), ForbiddenComposite->ChestFinish,
		ForbiddenFinish);
	TestEqual(TEXT("It draws both kit parts"), ForbiddenComposite->PartMeshes.Num(), 2);
	TestTrue(TEXT("Its retail lid bone is collapsed"), ForbiddenRig->IsBoneHiddenByName(TEXT("Part01")));
	// Once the palette's recolour latches, the same finish keeps the kit rather than releasing it.
	AttachAnimatedFixture(*ForbiddenActor, ForbiddenChest, false, true, ForbiddenFinish);
	ForbiddenComposite->Present(true);
	TestTrue(TEXT("Its recolour admits the kit"), ForbiddenComposite->bResting);
	TestEqual(TEXT("It still draws both kit parts"), ForbiddenComposite->PartMeshes.Num(), 2);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif
