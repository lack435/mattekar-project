#include "AcCreaturePilotComponent.h"
#include "AcRuntimeTexture.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreatureMarkings.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "Async/Async.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"

// The markings overlay's edge in texels, over the authored UV layout: a Near load's, and a Far load's, whose maps keep
// no edge past FarMapEdge either (ADR 0057). A correspondence costs 10 bytes a texel, about 10 MB at Near.
static constexpr int32 MarkingMapSize = 1024;
static constexpr int32 FarMarkingMapSize = AcCreaturePilotPayload::FarMapEdge;

static TAutoConsoleVariable<int32> CVarCreatureMarkings(
	TEXT("ac.CreatureMarkings"), 1,
	TEXT("1 paints the live retail variant's markings (palette.json marks) on authored creatures; 0 hides them."));

static float AcMarkingLuma(const FLinearColor& Color)
{
	return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B;
}

// The Local rig's triangles in its bind pose, each with the part it rides and the material slot it
// draws. The runtime mesh keeps CPU copies of its buffers; false when it does not.
static bool AcGatherLocalMarkingTriangles(const USkeletalMesh& Mesh, TArray<FAcMarkingTriangle>& OutTriangles)
{
	const FSkeletalMeshRenderData* RenderData = Mesh.GetResourceForRendering();
	if (!RenderData || RenderData->LODRenderData.IsEmpty()) { return false; }
	const FSkeletalMeshLODRenderData& Lod = RenderData->LODRenderData[0];
	const FPositionVertexBuffer& Positions = Lod.StaticVertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Vertices = Lod.StaticVertexBuffers.StaticMeshVertexBuffer;
	const FRawStaticIndexBuffer16or32Interface* Indices = Lod.MultiSizeIndexContainer.GetIndexBuffer();
	if (!Positions.GetAllowCPUAccess() || !Vertices.GetAllowCPUAccess() || !Indices || Indices->Num() == 0 ||
		!Lod.SkinWeightVertexBuffer.GetNeedsCPUAccess())
	{
		return false;
	}
	// The Local rig names one bone per Setup part: Part00, Part01, ...
	const FReferenceSkeleton& Reference = Mesh.GetRefSkeleton();
	TArray<int32> BonePart;
	BonePart.Init(INDEX_NONE, Reference.GetNum());
	for (int32 Bone = 0; Bone < Reference.GetNum(); ++Bone)
	{
		const FString Name = Reference.GetBoneName(Bone).ToString();
		if (Name.StartsWith(TEXT("Part")) && Name.Len() > 4 && Name.Mid(4).IsNumeric())
		{
			BonePart[Bone] = FCString::Atoi(*Name.Mid(4));
		}
	}
	for (const FSkelMeshRenderSection& Section : Lod.RenderSections)
	{
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			FAcMarkingTriangle Out;
			Out.Slot = Section.MaterialIndex;
			FVector3f* Corners[] = {&Out.A, &Out.B, &Out.C};
			FVector2f* Uvs[] = {&Out.UvA, &Out.UvB, &Out.UvC};
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Vertex = Indices->Get(Section.BaseIndex + Triangle * 3 + Corner);
				if (Vertex >= Positions.GetNumVertices()) { return false; }
				*Corners[Corner] = Positions.VertexPosition(Vertex);
				*Uvs[Corner] = Vertices.GetVertexUV(Vertex, 0);
				// A Local part is rigid: one influence, on its own bone.
				const int32 SectionBone = Lod.SkinWeightVertexBuffer.GetBoneIndex(Vertex, 0);
				const int32 Bone = Section.BoneMap.IsValidIndex(SectionBone) ? Section.BoneMap[SectionBone] : INDEX_NONE;
				if (Corner == 0) { Out.Part = BonePart.IsValidIndex(Bone) ? BonePart[Bone] : INDEX_NONE; }
			}
			OutTriangles.Add(Out);
		}
	}
	return !OutTriangles.IsEmpty();
}

// The drawn body's authored triangles posed by the fit at the Local bind, each with the Local part that carries most of
// its weight. The seam split keeps every authored triangle, its corners at the same place with the same UVs, and adds caps
// from vertex CapStart on, inside the body: those are skipped.
static void AcGatherAuthoredMarkingTriangles(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> Pose,
	TConstArrayView<int32> BoneParts, int32 CapStart, TArray<FAcMarkingTriangle>& OutTriangles)
{
	TArray<FTransform> Reference;
	for (const FAcRuntimeSkeletalBone& Bone : Mesh.Bones)
	{
		Reference.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Reference[Bone.ParentIndex] : Bone.Pose);
	}
	TArray<FTransform> Skinning;
	for (int32 Bone = 0; Bone < Reference.Num(); ++Bone)
	{
		Skinning.Add(Reference[Bone].Inverse() * Pose[Bone]);
	}
	TArray<FVector3f> Posed;
	Posed.Reserve(Mesh.Vertices.Num());
	for (const FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices)
	{
		FVector Point = FVector::ZeroVector;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			if (Vertex.BoneWeights[Influence] > 0.0f)
			{
				Point += Skinning[Vertex.InfluenceBone(Influence)].TransformPosition(FVector(Vertex.Position)) *
					Vertex.BoneWeights[Influence];
			}
		}
		Posed.Add(FVector3f(Point));
	}
	for (int32 First = 0; First + 2 < Mesh.Indices.Num(); First += 3)
	{
		if (FMath::Max3(Mesh.Indices[First], Mesh.Indices[First + 1], Mesh.Indices[First + 2]) >= static_cast<uint32>(CapStart))
		{
			continue;
		}
		FAcMarkingTriangle Out;
		TMap<int32, float> PartWeights;
		FVector3f* Corners[] = {&Out.A, &Out.B, &Out.C};
		FVector2f* Uvs[] = {&Out.UvA, &Out.UvB, &Out.UvC};
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FAcRuntimeSkinnedVertex& Vertex = Mesh.Vertices[Mesh.Indices[First + Corner]];
			*Corners[Corner] = Posed[Mesh.Indices[First + Corner]];
			*Uvs[Corner] = Vertex.UV;
			for (int32 Influence = 0; Influence < 4; ++Influence)
			{
				PartWeights.FindOrAdd(BoneParts[Vertex.InfluenceBone(Influence)]) += Vertex.BoneWeights[Influence];
			}
		}
		float Best = -1.0f;
		for (const TPair<int32, float>& Entry : PartWeights)
		{
			if (Entry.Value > Best) { Best = Entry.Value; Out.Part = Entry.Key; }
		}
		OutTriangles.Add(Out);
	}
}

static UTexture2D* AcCreateMarkingTexture(const TArray<FColor>& Pixels, int32 Size)
{
	UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8);
	if (!Texture) { return nullptr; }
	Texture->SRGB = true;
	void* Data = Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
	Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	return Texture;
}

void UAcCreaturePilotComponent::UpdateMarkings()
{
	// The palette loads with the tint; the review panel swaps materials while it records.
	if (!Palette.IsSet() || Palette->Marks.IsEmpty() || bReviewRecording) { return; }
	UMaterialInstanceDynamic* Material = FindOrCreateTintMaterial();
	USkeletalMeshComponent* Driver = Source.Get();
	UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	if (!Material || !Driver || !Driver->GetSkeletalMeshAsset() || !Characters || !MarkingsCache) { return; }
	// The load's markings: they go with it, at a tier swap or once no creature has drawn it for a while (#4799).
	FAcCreaturePilotMarkingsCache& Caches = *MarkingsCache;

	// One correspondence per Local rig and mark shifts (a review edits the shifts in place), built off the game thread.
	FString MapKey = FString::Printf(TEXT("%08X"), TargetSetupId);
	for (const TPair<int32, float>& Shift : Palette->MarkShifts) { MapKey += FString::Printf(TEXT("|%d:%g"), Shift.Key, Shift.Value); }
	FAcMarkingMapEntry& MapEntry = Caches.Maps.FindOrAdd(MapKey);
	if (!MapEntry.Map.IsValid() && !MapEntry.Pending.IsValid() && !MapEntry.bFailed)
	{
		TArray<FAcMarkingTriangle> Local;
		TArray<FTransform> Pose, RenderPose;
		FString Error;
		if (!AcGatherLocalMarkingTriangles(*Driver->GetSkeletalMeshAsset(), Local))
		{ Error = TEXT("the Local mesh keeps no CPU geometry"); }
		else if (!RenderData.IsValid())
		{ Error = TEXT("the pilot keeps no body to build it from"); }
		else if (Fit.SolveBind(Pose, Error, FitSettings))
		{
			// At the bind every joint holds, so each seam ghost rests on its source bone.
			AcCreaturePilotSeams::PoseRender(Pose, {}, Fit.GetBoneParts(), SeamGhosts, RenderPose);
		}
		if (RenderPose.IsEmpty())
		{
			MapEntry.bFailed = true;
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT markings unavailable for setup 0x%08X: %s"), TargetSetupId, *Error);
			return;
		}
		const int32 MapSize = bFarPayload ? FarMarkingMapSize : MarkingMapSize;
		// The worker poses the body itself: a Near one's tens of thousands of triangles held the game thread for a frame
		// (#9356). It keeps the body's load alive until it is done.
		MapEntry.Pending = Async(EAsyncExecution::ThreadPool, [Body = RenderData, RenderPose = MoveTemp(RenderPose),
			BoneParts = RenderBoneParts, CapStart = RenderCapStart, Local = MoveTemp(Local), SetupId = TargetSetupId,
			Shifts = Palette->MarkShifts, MapSize]()
		{
			const double Start = FPlatformTime::Seconds();
			TArray<FAcMarkingTriangle> Authored;
			AcGatherAuthoredMarkingTriangles(*Body, RenderPose, BoneParts, CapStart, Authored);
			FAcCreatureMarkingMap Map = AcBuildCreatureMarkingMap(Authored, Local, MapSize, Shifts);
			UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT markings correspondence for setup 0x%08X built in %.0f ms at %d px (%d authored, %d Local triangles)"),
				SetupId, (FPlatformTime::Seconds() - Start) * 1000.0, MapSize, Authored.Num(), Local.Num());
			return Map;
		});
	}
	if (MapEntry.Pending.IsValid())
	{
		if (!MapEntry.Pending.IsReady()) { return; }
		MapEntry.Map = MakeShared<const FAcCreatureMarkingMap>(MapEntry.Pending.Consume());
		MapEntry.Pending = {};
		MapEntry.bFailed = MapEntry.Map->IsEmpty();
		UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT markings correspondence for setup 0x%08X: %s"),
			TargetSetupId, MapEntry.bFailed ? TEXT("empty") : TEXT("ready"));
	}
	if (!MapEntry.Map.IsValid() || MapEntry.bFailed) { return; }

	// The live variant's paint; a new one composes its overlay off the game thread.
	uint32 Signature = 0;
	TArray<const FAcRuntimePaletteIndexMap*> SlotMaps;
	TArray<TConstArrayView<uint32>> SlotColors;
	TArray<bool> SlotClipmaps;
	const bool bPainted = Characters->ForEachRuntimePaintedSlot(TargetObjectId,
		[&](int32 Slot, const FAcRuntimePaletteIndexMap& Map, TConstArrayView<uint32> Colors, bool bClipmap)
		{
			if (Slot >= SlotMaps.Num())
			{
				SlotMaps.SetNumZeroed(Slot + 1);
				SlotColors.SetNum(Slot + 1);
				SlotClipmaps.SetNumZeroed(Slot + 1);
			}
			SlotMaps[Slot] = &Map;
			SlotColors[Slot] = Colors;
			SlotClipmaps[Slot] = bClipmap;
		}, Signature);
	if (!bPainted) { return; }
	const FString OverlayKey = FString::Printf(TEXT("%s|%08X"), *MapKey, Signature);
	FAcMarkingOverlayEntry& Overlay = Caches.Overlays.FindOrAdd(OverlayKey);
	if (!bMarkingsResolved || Signature != MarkingSignature)
	{
		if (!Overlay.bEmpty && !Overlay.Texture.IsValid() && !Overlay.Pending.IsValid())
		{
			// Copy what the worker reads: the maps are only valid for this call.
			TArray<FAcRuntimePaletteIndexMap> Maps;
			TArray<TArray<uint32>> Colors;
			for (int32 Slot = 0; Slot < SlotMaps.Num(); ++Slot)
			{
				Maps.Add(SlotMaps[Slot] ? *SlotMaps[Slot] : FAcRuntimePaletteIndexMap());
				Colors.Add(TArray<uint32>(SlotColors[Slot]));
			}
			// Retail colours sit at the retail body's exposure; the skin's reference brings them to the
			// authored body's, so a mark keeps its contrast with the skin around it.
			const FAcCreaturePilotTintRegion& Skin = Palette->Regions[0];
			const float Brightness = Skin.Reach > 0
				? FMath::Clamp(AcMarkingLuma(Skin.Authored) / FMath::Max(AcMarkingLuma(Skin.Reference), 1e-4f), 0.25f, 4.0f) : 1.0f;
			Overlay.Pending = Async(EAsyncExecution::ThreadPool, [Map = MapEntry.Map, Maps = MoveTemp(Maps),
				Colors = MoveTemp(Colors), Clipmaps = SlotClipmaps, Marks = Palette->Marks, Brightness]()
			{
				TArray<FAcMarkingSlotPaint> Paint;
				for (int32 Slot = 0; Slot < Maps.Num(); ++Slot)
				{
					Paint.Add({Maps[Slot].Indices.IsEmpty() ? nullptr : &Maps[Slot], Colors[Slot], Clipmaps[Slot]});
				}
				// The overlay's reach, measured: the authored texels with a Local point, the slots whose live
				// paint holds a mark index at all, and the texels that drew one.
				int32 Mapped = 0, MarkedSlots = 0, Marked = 0;
				for (const int16 Slot : Map->Slots) { Mapped += Slot != INDEX_NONE ? 1 : 0; }
				for (int32 Slot = 0; Slot < Maps.Num(); ++Slot)
				{
					const bool bClipmap = Clipmaps.IsValidIndex(Slot) && Clipmaps[Slot];
					MarkedSlots += Maps[Slot].Indices.View().ContainsByPredicate([&Marks, bClipmap](uint16 Index)
					{
						return AcIsCreatureMarkIndex(Index, bClipmap, Marks);
					}) ? 1 : 0;
				}
				TArray<FColor> Pixels;
				if (!AcComposeCreatureMarkings(*Map, Paint, Marks, Brightness, Pixels))
				{
					Pixels.Reset();
				}
				for (const FColor& Pixel : Pixels) { Marked += Pixel.A > 0 ? 1 : 0; }
				UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT markings overlay: %d mapped texels, %d of %d slots paint a mark, %d texels marked"),
					Mapped, MarkedSlots, Maps.Num(), Marked);
				return Pixels;
			});
		}
		if (Overlay.Pending.IsValid())
		{
			if (!Overlay.Pending.IsReady()) { return; }
			const TArray<FColor> Pixels = Overlay.Pending.Consume();
			Overlay.Pending = {};
			Overlay.bEmpty = Pixels.IsEmpty();
			Overlay.Texture = Overlay.bEmpty ? nullptr : AcCreateMarkingTexture(Pixels, MapEntry.Map->Size);
		}
		MarkingTexture = Overlay.Texture.Get();
		MarkingSignature = Signature;
		bMarkingsResolved = true;
		if (MarkingTexture) { Material->SetTextureParameterValue(TEXT("MarkingsMap"), MarkingTexture); }
		UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT object=0x%08X markings %s"), TargetObjectId,
			MarkingTexture ? TEXT("painted") : TEXT("none"));
	}
	const float Strength = MarkingTexture && CVarCreatureMarkings.GetValueOnGameThread() != 0 ? 1.0f : 0.0f;
	if (Strength != AppliedMarkingStrength)
	{
		Material->SetScalarParameterValue(TEXT("MarkingsStrength"), Strength);
		const FAcCreaturePilotTintRegion& Skin = Palette->Regions[0];
		Material->SetScalarParameterValue(TEXT("MarkingsDetailLuma"), AcMarkingLuma(Skin.Authored));
		AppliedMarkingStrength = Strength;
	}
}
