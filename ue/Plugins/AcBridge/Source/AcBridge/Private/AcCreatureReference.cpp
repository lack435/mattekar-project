#include "AcCreatureReference.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCaptureBackground.h"
#include "AcCaptureStreaming.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "AcUiModel.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static constexpr int32 ReferenceImageSize = 1024;

static FString ReferenceError(const FString& Message)
{
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("error"), Message);
	FString Text;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
	return Text;
}

static FString ReferenceHex(uint32 Value)
{
	return FString::Printf(TEXT("0x%08X"), Value);
}

// Extents accumulate in the creature's own frame (X forward, Y right, Z up, origin at the
// actor) so they read as depth, width and height whichever way the creature faces.
static void AddReferencePoint(FBox& Box, const FTransform& CreatureFrame, const FVector& WorldPoint)
{
	Box += CreatureFrame.InverseTransformPosition(WorldPoint);
}

static void AddReferenceBox(FBox& Box, const FTransform& CreatureFrame, const FBox& WorldBox)
{
	FVector Corners[8];
	WorldBox.GetVertices(Corners);
	for (const FVector& Corner : Corners)
	{
		AddReferencePoint(Box, CreatureFrame, Corner);
	}
}

// Every vertex of the mesh, skinned to the current pose or in its rest pose. Component
// bounds come from the rest-pose asset, so they do not measure a posed creature. Returns
// false when the mesh keeps no CPU copy of its vertices.
static bool AddReferenceMeshPoints(FBox& Box, const FTransform& CreatureFrame,
	USkeletalMeshComponent& Mesh, bool bPosed)
{
	FSkeletalMeshRenderData* RenderData = Mesh.GetSkeletalMeshRenderData();
	if (!RenderData || RenderData->LODRenderData.IsEmpty())
	{
		return false;
	}
	FSkeletalMeshLODRenderData& Lod = RenderData->LODRenderData[0];
	const FPositionVertexBuffer& Positions = Lod.StaticVertexBuffers.PositionVertexBuffer;
	FSkinWeightVertexBuffer* Weights = Mesh.GetSkinWeightBuffer(0);
	if (!Positions.GetAllowCPUAccess() || Positions.GetNumVertices() == 0 || !Weights ||
		!Weights->GetNeedsCPUAccess())
	{
		return false;
	}
	const FTransform ToWorld = Mesh.GetComponentTransform();
	if (!bPosed)
	{
		for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
		{
			AddReferencePoint(Box, CreatureFrame, ToWorld.TransformPosition(FVector(Positions.VertexPosition(Index))));
		}
		return true;
	}
	TArray<FMatrix44f> RefToLocals;
	Mesh.CacheRefToLocalMatrices(RefToLocals);
	TArray<FVector3f> Skinned;
	USkeletalMeshComponent::ComputeSkinnedPositions(&Mesh, Skinned, RefToLocals, Lod, *Weights);
	for (const FVector3f& Point : Skinned)
	{
		AddReferencePoint(Box, CreatureFrame, ToWorld.TransformPosition(FVector(Point)));
	}
	return !Skinned.IsEmpty();
}

// Adds an actor's visible geometry to the capture, to OutShown and to the extents. OutRest, when
// given, also receives the rest pose. Returns how many components were shown.
static int32 AddReferenceActor(USceneCaptureComponent2D& Capture, const FTransform& CreatureFrame,
	AActor& Actor, TArray<UPrimitiveComponent*>& OutShown, FBox& OutPosed, FBox* OutRest, bool& bOutVertexExact)
{
	int32 Shown = 0;
	TInlineComponentArray<UPrimitiveComponent*> Components(&Actor);
	for (UPrimitiveComponent* Component : Components)
	{
		if (!Component->IsVisible() || Component->bHiddenInGame)
		{
			continue;
		}
		Capture.ShowOnlyComponent(Component);
		OutShown.Add(Component);
		++Shown;
		USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Component);
		if (!Mesh || !AddReferenceMeshPoints(OutPosed, CreatureFrame, *Mesh, true))
		{
			AddReferenceBox(OutPosed, CreatureFrame, Component->Bounds.GetBox());
			bOutVertexExact = false;
		}
		if (OutRest && (!Mesh || !AddReferenceMeshPoints(*OutRest, CreatureFrame, *Mesh, false)))
		{
			AddReferenceBox(*OutRest, CreatureFrame, Component->Bounds.GetBox());
		}
	}
	return Shown;
}

// One capture renders the colour and a second finds the empty background around the subject,
// which becomes transparent (translucent surfaces stay, at partial alpha). Returns false when
// either readback fails.
static bool CaptureReferenceView(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Color,
	UTextureRenderTarget2D& Background, ESceneCaptureSource Source, double FarthestSubjectDepth, FImage& OutImage)
{
	Capture.TextureTarget = &Color;
	Capture.CaptureSource = Source;
	Capture.CaptureScene();
	if (!FImageUtils::GetRenderTargetImage(&Color, OutImage) || OutImage.Format != ERawImageFormat::BGRA8)
	{
		return false;
	}
	return AcCutOutBackground(Capture, Background, FarthestSubjectDepth, OutImage);
}

static TSharedRef<FJsonObject> ReferenceExtentJson(const FBox& Box)
{
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetNumberField(TEXT("height_m"), (Box.Max.Z - Box.Min.Z) / 100.0);
	Json->SetNumberField(TEXT("width_m"), (Box.Max.Y - Box.Min.Y) / 100.0);
	Json->SetNumberField(TEXT("depth_m"), (Box.Max.X - Box.Min.X) / 100.0);
	// Lowest and highest point relative to the actor origin, which is the client's
	// ground contact: a large bottom offset means the mesh floats or sinks.
	Json->SetNumberField(TEXT("bottom_m"), Box.Min.Z / 100.0);
	Json->SetNumberField(TEXT("top_m"), Box.Max.Z / 100.0);
	return Json;
}

static int32 CountReferenceParts(AActor& Creature, int32& OutBones)
{
	OutBones = 0;
	USkeletalMeshComponent* Mesh = Creature.FindComponentByClass<USkeletalMeshComponent>();
	const USkeletalMesh* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	if (!Asset)
	{
		return 0;
	}
	// The Local rig names one bone per Setup part: Part00, Part01, ...
	const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
	OutBones = Skeleton.GetNum();
	int32 Parts = 0;
	while (Skeleton.FindBoneIndex(FName(*FString::Printf(TEXT("Part%02d"), Parts))) != INDEX_NONE)
	{
		++Parts;
	}
	return Parts;
}

FString AcCaptureCreatureReference(UWorld& World, const FString& ObjectIdText, const FString& ModeText)
{
	const FString Mode = ModeText.IsEmpty() ? FString(TEXT("neutral")) : ModeText;
	if (Mode != TEXT("neutral") && Mode != TEXT("world"))
	{
		return ReferenceError(TEXT("Mode must be neutral or world"));
	}
	const bool bNeutral = Mode == TEXT("neutral");
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	if (!Bridge)
	{
		return ReferenceError(TEXT("No bridge in this world"));
	}
	uint32 ObjectId = 0;
	if (ObjectIdText.IsEmpty())
	{
		const UAcUiModel* Ui = Bridge->GetUiModel();
		if (Ui && Ui->GetSelection().bValid && Ui->GetSelection().bHasTarget)
		{
			ObjectId = static_cast<uint32>(Ui->GetSelection().SelectedIid);
		}
	}
	else
	{
		TCHAR* End = nullptr;
		const uint64 Parsed = FCString::Strtoui64(*ObjectIdText, &End, 0);
		if (!End || *End != 0 || Parsed > MAX_uint32)
		{
			return ReferenceError(TEXT("Invalid object ID"));
		}
		ObjectId = static_cast<uint32>(Parsed);
	}
	if (ObjectId == 0)
	{
		return ReferenceError(TEXT("Select a creature or pass its object ID"));
	}

	const UAcObjectMirror* Mirror = Bridge->GetDomain<UAcObjectMirror>();
	const UAcPresentationFrameDomain* Presentation = Bridge->GetDomain<UAcPresentationFrameDomain>();
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* Object = Frame.IsValid() ? Frame->FindObject(ObjectId) : nullptr;
	AActor* Creature = Mirror ? Mirror->FindMirroredActor(ObjectId) : nullptr;
	if (!Object || !Creature || Creature->IsHidden())
	{
		return ReferenceError(TEXT("Object is not a live mirrored actor in this frame"));
	}

	// AC creatures face their local +Y; the mirror negates Y, so the actor faces its -Y.
	const double FacingYaw = (-Creature->GetActorRightVector()).Rotation().Yaw;
	const FTransform CreatureFrame(FRotator(0, FacingYaw, 0), Creature->GetActorLocation());

	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* CaptureActor = World.SpawnActor<AActor>(Parameters);
	if (!CaptureActor)
	{
		return ReferenceError(TEXT("Capture actor unavailable"));
	}
	USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(CaptureActor, NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(Capture);
	CaptureActor->AddInstanceComponent(Capture);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	// Registering resets ShowFlags to the class defaults (USceneCaptureComponent::OnRegister): set them after.
	Capture->RegisterComponent();
	Capture->bAlwaysPersistRenderingState = true;
	Capture->CaptureSource = SCS_FinalColorLDR;
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	// Orthographic, so every view shares one scale and reads as a modelling reference.
	Capture->ProjectionType = ECameraProjectionMode::Orthographic;
	Capture->bAutoCalculateOrthoPlanes = false;
	Capture->ShowFlags.SetMotionBlur(false);
	Capture->ShowFlags.SetTemporalAA(false);
	Capture->ShowFlags.SetFog(false);
	Capture->ShowFlags.SetAtmosphere(false);
	Capture->ShowFlags.SetVolumetricFog(false);
	Capture->ShowFlags.SetPostProcessing(true);
	FPostProcessSettings& Post = Capture->PostProcessSettings;
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = bNeutral ? 0.0f :
		UAcLightingController::GetEffectiveExposureEV() + UAcLightingController::GetWeatherExposureOffsetEV();
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0;
	Post.bOverride_BloomIntensity = true;
	Post.BloomIntensity = 0;
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Target->InitCustomFormat(ReferenceImageSize, ReferenceImageSize, PF_B8G8R8A8, false);
	UTextureRenderTarget2D* BackgroundTarget = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	BackgroundTarget->InitCustomFormat(ReferenceImageSize, ReferenceImageSize, PF_A32B32G32R32F, true);
	Capture->TextureTarget = Target;

	FBox Posed(ForceInit);
	FBox Rest(ForceInit);
	bool bVertexExact = true;
	TArray<UPrimitiveComponent*> Shown;
	if (AddReferenceActor(*Capture, CreatureFrame, *Creature, Shown, Posed, &Rest, bVertexExact) == 0 || !Posed.IsValid)
	{
		CaptureActor->Destroy();
		return ReferenceError(TEXT("Creature has no visible geometry yet"));
	}
	FBox WithEquipment = Posed;
	TArray<TSharedPtr<FJsonValue>> Equipment;
	for (const FAcObjectAttachmentV1& Attachment : Frame->Attachments)
	{
		// Wielded items are rigid meshes; their bounds are exact enough and do not affect
		// how the body was measured.
		bool bItemExact = true;
		AActor* Item = Attachment.ParentId == ObjectId ? Mirror->FindMirroredActor(Attachment.ObjectId) : nullptr;
		if (Item && !Item->IsHidden() &&
			AddReferenceActor(*Capture, CreatureFrame, *Item, Shown, WithEquipment, nullptr, bItemExact) > 0)
		{
			Equipment.Add(MakeShared<FJsonValueString>(ReferenceHex(Attachment.ObjectId)));
		}
	}

	// A creature pilot draws its replacement in the source's place and takes the source out of the main pass,
	// which a scene capture honours too, so a piloted creature captured as nothing. The reference is the retail
	// creature: bring its source back for these synchronous captures (each flushes render state first) and hand
	// it back to the pilot before the frame is drawn (#4950).
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Suppressed;
	for (UPrimitiveComponent* Component : Shown)
	{
		if (!Component->bRenderInMainPass)
		{
			Component->SetRenderInMainPass(true);
			Suppressed.Add(Component);
		}
	}
	ON_SCOPE_EXIT
	{
		for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Suppressed)
		{
			if (Component.IsValid())
			{
				Component->SetRenderInMainPass(false);
			}
		}
	};

	// Neutral reads base colour, or unlit colour for a translucent creature (#4950).
	const bool bUnlit = bNeutral && AcSetNeutralCaptureSource(*Capture, *Target, Shown);
	const ESceneCaptureSource Source = bNeutral ? Capture->CaptureSource.GetValue() : SCS_FinalColorLDR;

	// One sphere frames every angle, so all five views share one scale.
	const FVector Center = CreatureFrame.TransformPosition(WithEquipment.GetCenter());
	const double Radius = FMath::Max(10.0, WithEquipment.GetExtent().Size());
	const double OrthoWidth = Radius * 2.1;
	const double Distance = Radius * 4.0 + 200.0;
	Capture->OrthoWidth = OrthoWidth;

	const uint32 SetupId = Object->Object.setup_id;
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("CreatureReference"), FString::Printf(TEXT("%08X-%08X-%s"), SetupId, ObjectId,
			*FGuid::NewGuid().ToString(EGuidFormats::Digits))));
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		CaptureActor->Destroy();
		return ReferenceError(TEXT("Cannot create output directory"));
	}

	struct FReferenceView
	{
		const TCHAR* Angle;
		double YawOffset;
		bool bAbove;
	};
	static const FReferenceView Views[] = {
		{TEXT("front"), 0, false}, {TEXT("back"), 180, false}, {TEXT("left"), -90, false},
		{TEXT("right"), 90, false}, {TEXT("above"), 0, true}};
	// At full resolution, not the mips the game camera's distance wanted (#4323).
	AcStreamInCaptureTextures(*Capture);
	// The first capture of a fresh view state can come back unexposed; discard one.
	Capture->SetWorldLocationAndRotation(Center + FRotator(0, FacingYaw, 0).Vector() * Distance,
		FRotator(0, FacingYaw + 180, 0));
	Capture->CaptureScene();
	TArray<TSharedPtr<FJsonValue>> ViewJson;
	for (const FReferenceView& View : Views)
	{
		const FVector Eye = View.bAbove ? Center + FVector::UpVector * Distance
			: Center + FRotator(0, FacingYaw + View.YawOffset, 0).Vector() * Distance;
		// From above, keep the creature's front at the top of the image.
		const FRotator Look = View.bAbove ? FRotator(-90, FacingYaw, 0) : (Center - Eye).Rotation();
		Capture->SetWorldLocationAndRotation(Eye, Look);
		FImage Image;
		const FString Path = FPaths::Combine(Directory, FString(View.Angle) + TEXT(".png"));
		if (!CaptureReferenceView(*Capture, *Target, *BackgroundTarget, Source, Distance + Radius, Image) ||
			!FImageUtils::SaveImageByExtension(*Path, Image))
		{
			CaptureActor->Destroy();
			return ReferenceError(FString::Printf(TEXT("Image readback or write failed for %s"), View.Angle));
		}
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("angle"), View.Angle);
		Entry->SetStringField(TEXT("path"), Path);
		ViewJson.Add(MakeShared<FJsonValueObject>(Entry));
	}
	CaptureActor->Destroy();

	int32 Bones = 0;
	const int32 Parts = CountReferenceParts(*Creature, Bones);
	TSharedRef<FJsonObject> Rig = MakeShared<FJsonObject>();
	Rig->SetNumberField(TEXT("parts"), Parts);
	Rig->SetNumberField(TEXT("bones"), Bones);
	TSharedRef<FJsonObject> Visual = MakeShared<FJsonObject>();
	Visual->SetObjectField(TEXT("posed"), ReferenceExtentJson(Posed));
	Visual->SetObjectField(TEXT("rest"), ReferenceExtentJson(Rest.IsValid ? Rest : Posed));
	Visual->SetObjectField(TEXT("posed_with_equipment"), ReferenceExtentJson(WithEquipment));
	Visual->SetStringField(TEXT("body_measured_from"), bVertexExact ? TEXT("mesh vertices") : TEXT("component bounds"));
	// Instances of one Setup vary in scale; a replacement is authored at scale 1.
	const FBox& RestBox = Rest.IsValid ? Rest : Posed;
	const double ObjectScale = FMath::Max(static_cast<double>(Object->Object.scale), 0.01);
	Visual->SetNumberField(TEXT("rest_height_at_scale_1_m"), (RestBox.Max.Z - RestBox.Min.Z) / 100.0 / ObjectScale);

	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("object_id"), ReferenceHex(ObjectId));
	Json->SetStringField(TEXT("setup_id"), ReferenceHex(SetupId));
	Json->SetNumberField(TEXT("weenie_class_id"), Object->Object.weenie_class_id);
	Json->SetNumberField(TEXT("object_scale"), Object->Object.scale);
	Json->SetStringField(TEXT("mode"), Mode);
	Json->SetStringField(TEXT("colour_source"), !bNeutral ? TEXT("lit final colour")
		: bUnlit ? TEXT("unlit colour (translucent sections)") : TEXT("base colour"));
	Json->SetStringField(TEXT("directory"), Directory);
	Json->SetArrayField(TEXT("views"), ViewJson);
	Json->SetNumberField(TEXT("centimeters_per_pixel"), OrthoWidth / ReferenceImageSize);
	Json->SetNumberField(TEXT("facing_yaw_degrees"), FacingYaw);
	Json->SetArrayField(TEXT("equipment"), Equipment);
	Json->SetObjectField(TEXT("rig"), Rig);
	Json->SetObjectField(TEXT("visual"), Visual);
	Json->SetStringField(TEXT("physics"), FString::Printf(
		TEXT("not published by the bridge; run datpipe inspect %s for height, radius and cylinders"), *ReferenceHex(SetupId)));
	FString Text;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
	if (!FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Directory, TEXT("reference.json"))))
	{
		return ReferenceError(FString::Printf(TEXT("Views written to %s but reference.json could not be saved"), *Directory));
	}
	return Text;
}

static FAutoConsoleCommandWithWorldAndArgs CreatureReferenceCommand(
	TEXT("ac.CreatureReference"),
	TEXT("Five orthographic reference views and visual extents of a live creature, registered or not. "
		"Args: [object ID] [neutral|world]; no ID uses the selection."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World)
		{
			return;
		}
		FString ObjectId;
		FString Mode;
		for (const FString& Arg : Args)
		{
			if (Arg == TEXT("neutral") || Arg == TEXT("world"))
			{
				Mode = Arg;
			}
			else
			{
				ObjectId = Arg;
			}
		}
		UE_LOG(LogAcBridge, Display, TEXT("ac.CreatureReference: %s"),
			*AcCaptureCreatureReference(*World, ObjectId, Mode));
	}));
