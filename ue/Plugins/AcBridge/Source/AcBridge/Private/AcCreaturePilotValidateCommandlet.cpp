#include "AcCreaturePilotValidateCommandlet.h"
#include "AcCharacterLod.h"
#include "AcCreaturePilotPayload.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotBoneMap.h"
#include "AcCreaturePilotGrip.h"
#include "AcCreatureVariantTint.h"
#include "AcCreaturePilotFaces.h"
#include "AcCreaturePilotFx.h"
#include "AcCreaturePilotFitSettings.h"
#include "AcCreaturePilotOwnedParts.h"
#include "AcCreatureRegionMask.h"
#include "AcBridgeLog.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

UAcCreaturePilotValidateCommandlet::UAcCreaturePilotValidateCommandlet()
{
	IsClient = false; IsServer = false; IsEditor = true; LogToConsole = true;
}

int32 UAcCreaturePilotValidateCommandlet::Main(const FString& Params)
{
	FString Directory;
	if (!FParse::Value(*Params,TEXT("Directory="),Directory))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Provide -Directory=<independent payload directory>")); return 1; }
	FString Json, Error;
	FAcRuntimeSkeletalMeshData Mesh;
	if (!FFileHelper::LoadFileToString(Json,*FPaths::Combine(Directory,TEXT("mesh.json"))) ||
		!AcReadCreaturePilotPayload(Json,Mesh,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature payload rejected: %s"),*Error); return 1; }
	// Coarser levels of detail (#4527) decode as the runtime reads them, on the detail level's bones.
	int32 Levels = 0;
	for (int32 Level = 1; FPaths::FileExists(FPaths::Combine(Directory,FString::Printf(TEXT("lod%d"),Level),TEXT("mesh.json"))); ++Level)
	{
		FString LevelJson;
		FAcRuntimeSkeletalMeshData LevelMesh;
		bool bSameBones = FFileHelper::LoadFileToString(LevelJson,*FPaths::Combine(Directory,FString::Printf(TEXT("lod%d"),Level),TEXT("mesh.json"))) &&
			AcReadCreaturePilotPayload(LevelJson,LevelMesh,Error) && LevelMesh.Bones.Num() == Mesh.Bones.Num();
		for (int32 Bone = 0; bSameBones && Bone < Mesh.Bones.Num(); ++Bone)
		{
			bSameBones = LevelMesh.Bones[Bone].Name == Mesh.Bones[Bone].Name && LevelMesh.Bones[Bone].ParentIndex == Mesh.Bones[Bone].ParentIndex;
		}
		if (!bSameBones)
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature lod%d/mesh.json rejected: %s"),Level,Error.IsEmpty() ? TEXT("not on the detail mesh's bones") : *Error); return 1; }
		Levels = Level;
	}
	if (Levels > 0)
	{
		FString LodsJson;
		FAcCharacterLodRule LodRule;
		if (!FFileHelper::LoadFileToString(LodsJson,*FPaths::Combine(Directory,TEXT("lods.json"))) ||
			!AcCharacterLod::ReadRule(LodsJson,Levels,LodRule,Error))
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature lods.json rejected: %s"),Error.IsEmpty() ? TEXT("missing beside the levels") : *Error); return 1; }
	}
	TArray<FString> Files;
	if (!AcCreaturePilotMaterialFiles(Directory,Files,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("%s"),*Error); return 1; }
	for (const FString& File : Files)
	{
		FImage Image;
		if (!FImageUtils::LoadImage(*FPaths::Combine(Directory,File),Image))
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature texture cannot be decoded: %s"),*File); return 1; }
	}
	if (!AcLoadCreaturePilotMaterial(Directory,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature material rejected: %s"),*Error); return 1; }
	FAcCreaturePilotGrips Grips;
	FAcCreaturePilotFitSettings FitSettings;
	if (!AcLoadCreaturePilotFitSettings(Directory,FitSettings,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature fit.json rejected: %s"),*Error); return 1; }
	if (FPaths::FileExists(FPaths::Combine(Directory, TEXT("regions-skin-cloth-metal.png"))))
	{
		FImage Regions;
		if (!AcLoadCreatureRegionMask(Directory, Regions, Error))
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature regions rejected: %s"),*Error); return 1; }
	}
	TOptional<FAcCreaturePilotBoneMap> BoneMap;
	if (!AcLoadCreaturePilotBoneMap(Directory,Mesh.Bones,BoneMap,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature %s"),*Error); return 1; }
	if (!BoneMap && Mesh.Bones.Num() != 28)
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature payload has %d bones: the humanoid pilot rig needs 28, other rigs a bones.json"),Mesh.Bones.Num()); return 1; }
	TOptional<FAcCreaturePilotPalette> Palette;
	if (!AcLoadCreaturePilotPalette(Directory,Palette,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature %s"),*Error); return 1; }
	TOptional<FAcCreaturePilotFaces> Faces;
	if (!AcLoadCreaturePilotFaces(Directory,Faces,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature %s"),*Error); return 1; }
	if (Faces)
	{
		// faces.png stacks one square tile per retail face, top to bottom.
		FImage FaceTiles;
		FIntPoint Size = FIntPoint::ZeroValue;
		if (!AcLoadPayloadMapPixels(Directory,TEXT("faces.png"),FaceTiles,0,&Size) || Size.X <= 0 ||
			Size.Y != Size.X * Faces->Tiles.Num())
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature faces.png must decode as %d square tiles stacked top to bottom"),Faces->Tiles.Num()); return 1; }
		// faces-glow.png, optional, is laid out tile for tile as faces.png.
		FImage GlowTiles;
		FIntPoint GlowSize = FIntPoint::ZeroValue;
		if (AcPayloadMapExists(Directory,TEXT("faces-glow.png")) &&
			(!AcLoadPayloadMapPixels(Directory,TEXT("faces-glow.png"),GlowTiles,0,&GlowSize) || GlowSize != Size))
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature faces-glow.png must decode at faces.png's size (%dx%d)"),Size.X,Size.Y); return 1; }
	}
	TArray<FName> BoneNames;
	for (const FAcRuntimeSkeletalBone& Bone : Mesh.Bones) { BoneNames.Add(Bone.Name); }
	TOptional<FAcCreaturePilotFx> Fx;
	if (!AcLoadCreaturePilotFx(Directory,BoneNames,Fx,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature %s"),*Error); return 1; }
	if (Fx && Fx->FurSwayCm > 0 && !Mesh.bVertexColors)
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature fx.json fur_sway_cm needs the mesh's per-vertex sway weights")); return 1; }
	if (Fx && Fx->GlowPulsePeriod > 0 && !AcPayloadMapExists(Directory,TEXT("emissive.png")))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature fx.json glow_pulse needs emissive.png")); return 1; }
	// A see-through body loads its own master (M_CreaturePilotPbrTranslucent), which needs the PBR trio.
	if (Fx && Fx->Translucency > 0 && !AcLoadCreaturePilotMaterial(Directory,Error,Fx->Translucency))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature translucent material rejected: %s"),*Error); return 1; }
	const FString EmissivePath = FPaths::Combine(Directory,TEXT("emissive.png"));
	FImage Emissive;
	if (FPaths::FileExists(EmissivePath) && (Files.Num() != 4 || !FImageUtils::LoadImage(*EmissivePath,Emissive)))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature emissive.png needs the PBR maps and must decode")); return 1; }
	const FString GripsPath = FPaths::Combine(Directory,TEXT("grips.json"));
	if (FPaths::FileExists(GripsPath))
	{
		FString GripsJson;
		if (!FFileHelper::LoadFileToString(GripsJson,*GripsPath) || !AcReadCreaturePilotGrips(GripsJson,Grips,Error))
		{ UE_LOG(LogAcCharacter,Error,TEXT("Creature grips.json rejected: %s"),*Error); return 1; }
	}
	FAcCreaturePilotOwnedParts OwnedParts;
	if (!AcLoadCreaturePilotOwnedParts(Directory,OwnedParts,Error))
	{ UE_LOG(LogAcCharacter,Error,TEXT("Creature %s"),*Error); return 1; }
	UE_LOG(LogAcCharacter,Display,TEXT("Independent creature validation PASS: %d bones, %d vertices, %d triangles, %d coarser levels, %d textures, grips %s, %s binding%s; no Local archives or asset writes"),
		Mesh.Bones.Num(),Mesh.Vertices.Num(),Mesh.Indices.Num()/3,Levels,Files.Num(),
		Grips.bAuthored ? TEXT("authored") : TEXT("identity"),
		BoneMap ? *FString::Printf(TEXT("rigid %d-part"),BoneMap->LocalParts) : TEXT("humanoid"),
		Palette ? TEXT(", variant tint") : TEXT(""));
	return 0;
}
