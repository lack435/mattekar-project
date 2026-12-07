#include "AcSandEntrance.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"

#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSandEntranceKit.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"

#include <cfloat>

bool AcSandEntrance::IsEntrance(uint32 Identity)
{
	return Identity == ExteriorId || (Identity >= 0x05470000 && Identity <= 0x05470003);
}

TArray<FSoftObjectPath> AcSandEntrance::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("DA_Entrance"))};
}

// These scalar surface queries never become saved art. Every copy fits to its
// native shell in its own frame; authoring only supplies independent candidates.
static bool SurfaceAt(const FStaticMeshLODResources& Surface, double X, double Y, FVector& OutPoint, FVector& OutNormal)
{
	bool bFound = false;
	double Highest = -DBL_MAX;
	for (int32 Index = 0; Index < Surface.IndexBuffer.GetNumIndices(); Index += 3)
	{
		const FVector A(Surface.VertexBuffers.PositionVertexBuffer.VertexPosition(Surface.IndexBuffer.GetIndex(Index)));
		const FVector B(Surface.VertexBuffers.PositionVertexBuffer.VertexPosition(Surface.IndexBuffer.GetIndex(Index + 1)));
		const FVector C(Surface.VertexBuffers.PositionVertexBuffer.VertexPosition(Surface.IndexBuffer.GetIndex(Index + 2)));
		const double Determinant = (B.Y - C.Y) * (A.X - C.X) + (C.X - B.X) * (A.Y - C.Y);
		if (FMath::Abs(Determinant) < 0.00001) { continue; }
		const double U = ((B.Y - C.Y) * (X - C.X) + (C.X - B.X) * (Y - C.Y)) / Determinant;
		const double V = ((C.Y - A.Y) * (X - C.X) + (A.X - C.X) * (Y - C.Y)) / Determinant;
		if (U < -0.00001 || V < -0.00001 || U + V > 1.00001) { continue; }
		const double Height = U * A.Z + V * B.Z + (1 - U - V) * C.Z;
		if (Height <= Highest) { continue; }
		const FVector Normal = FVector::CrossProduct(C - A, B - A).GetSafeNormal();
		if (Normal.Z < 0.12) { continue; }
		Highest = Height;
		OutNormal = Normal;
		OutPoint = FVector(X, Y, Height);
		bFound = true;
	}
	return bFound;
}

static bool Fit(const FStaticMeshLODResources& Surface, const FAcSandEntranceScatter& Part,
	const FAcSandEntranceRequest& Candidate, FTransform& OutTransform)
{
	FVector Point = FVector::ZeroVector;
	FVector Normal = FVector::UpVector;
	if (!SurfaceAt(Surface, Candidate.Position.X, Candidate.Position.Y, Point, Normal)) { return false; }
	FVector Along = FVector::DownVector - Normal * FVector::DotProduct(FVector::DownVector, Normal);
	if (Along.SizeSquared() < 0.0025)
	{
		Along = FVector(Point.X, Point.Y, 0);
		Along -= Normal * FVector::DotProduct(Along, Normal);
	}
	Along.Normalize();
	const FVector Across = FVector::CrossProduct(Along, Normal).GetSafeNormal();
	const FQuat Rotation = FRotationMatrix::MakeFromXY(Across, Along).ToQuat() * FQuat(FVector::UpVector, FMath::DegreesToRadians(Candidate.Yaw));
	OutTransform = FTransform(Rotation, Point);
	const bool bRock = Candidate.Size > 0;
	const double HalfWidth = bRock ? Candidate.Size * 0.5 : Part.SupportWidth * 0.5;
	const double HalfLength = bRock ? Candidate.Size * 0.5 : Part.SupportLength * 0.5;
	for (int32 X = -1; X <= 1; ++X)
	{
		for (int32 Y = -1; Y <= 1; ++Y)
		{
			if (!X && !Y) { continue; }
			const FVector Corner = OutTransform.TransformPosition(FVector(X * HalfWidth, Y * HalfLength, 0));
			FVector Sample = FVector::ZeroVector;
			FVector SampleNormal = FVector::UpVector;
			if (!SurfaceAt(Surface, Corner.X, Corner.Y, Sample, SampleNormal) ||
				FVector::DotProduct(Normal, SampleNormal) < 0.996 || FMath::Abs(Sample.Z - Corner.Z) > 1.5) { return false; }
		}
	}
	if (bRock)
	{
		const FBox Bounds = Part.Mesh->GetBoundingBox();
		const FVector Size = Bounds.GetSize();
		const FVector Scale(Candidate.Size / FMath::Max(Size.X, Size.Y), Candidate.Size / FMath::Max(Size.X, Size.Y), Candidate.Height / Size.Z);
		OutTransform.SetScale3D(Scale);
		OutTransform.SetLocation(Point + Rotation.RotateVector(FVector(0, 0, -Bounds.Min.Z * Scale.Z - Candidate.Height * 0.24)));
	}
	else if (Part.Mesh->GetBoundingBox().Max.Z / Normal.Z + 1.5 > 10) { return false; }
	return true;
}

static void AppendDonor(FProcMeshSection& Section, const FStaticMeshLODResources& Donor, const FTransform& Pose)
{
	const int32 Offset = Section.ProcVertexBuffer.Num();
	for (int32 Index = 0; Index < Donor.GetNumVertices(); ++Index)
	{
		FProcMeshVertex Vertex;
		Vertex.Position = Pose.TransformPosition(FVector(Donor.VertexBuffers.PositionVertexBuffer.VertexPosition(Index)));
		Vertex.Normal = Pose.TransformVectorNoScale(FVector(Donor.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Index)) / Pose.GetScale3D()).GetSafeNormal();
		Vertex.Tangent = FProcMeshTangent(Pose.TransformVectorNoScale(FVector(Donor.VertexBuffers.StaticMeshVertexBuffer.VertexTangentX(Index))).GetSafeNormal(), false);
		Vertex.UV0 = FVector2D(Vertex.Position.X / 110, Vertex.Position.Y / 110);
		Vertex.Color = Donor.VertexBuffers.ColorVertexBuffer.GetNumVertices() ? Donor.VertexBuffers.ColorVertexBuffer.VertexColor(Index) : FColor::White;
		Section.ProcVertexBuffer.Add(Vertex);
		Section.SectionLocalBox += Vertex.Position;
	}
	for (int32 Index = 0; Index < Donor.IndexBuffer.GetNumIndices(); ++Index)
	{
		Section.ProcIndexBuffer.Add(Offset + Donor.IndexBuffer.GetIndex(Index));
	}
}

class FAcSandEntrance
{
public:
	static bool Attach(UStaticMeshComponent& Source, uint32 Identity, const TArray<uint32>* Surfaces)
	{
		if (!AcSandEntrance::IsEntrance(Identity) || Source.ComponentHasTag(TEXT("MattekarSandEntranceBound"))) { return false; }
		if (!Surfaces || Surfaces->IsEmpty() || (*Surfaces)[0] != 0x080005BF) { return false; }
		const UAcSandEntranceKit* Kit = AcTownDecorationAssets::Resolve<UAcSandEntranceKit>(FString(AcSandEntrance::AssetRoot) + TEXT("DA_Entrance"));
		if (!Kit || !Kit->Bank || !Kit->BankDetail || !Kit->Sand || !Kit->Rim || !Kit->Ramp || !Source.GetStaticMesh()) { return false; }
		if (Kit->Scatter.IsEmpty()) { return false; }
		for (const UStaticMesh* Mesh : {Kit->Bank.Get(), Kit->BankDetail.Get()})
		{
			if (!Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.Num() != 4 || !Mesh->GetMaterial(0)) { return false; }
		}
		// Every section makes the same complete-bundle decision, so a partial kit
		// cannot hide the funnel after its exterior refused a missing donor.
		for (const FAcSandEntranceScatter& Part : Kit->Scatter)
		{
			const FStaticMeshRenderData* Donor = Part.Mesh ? Part.Mesh->GetRenderData() : nullptr;
			if (!Donor || !Part.Mesh->bAllowCPUAccess || Donor->LODResources.Num() != 4) { return false; }
		}
		UMaterialInterface* Finish = Kit->Sand.Get();
		if (Identity == AcSandEntrance::ExteriorId)
		{
			UAcBridgeSubsystem* Bridge = Source.GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
			UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
			UStaticMesh* Dressing = Streamer && Streamer->SandEntranceShell == Source.GetStaticMesh() ? Streamer->SandEntranceDressing.Get() : nullptr;
			if (!Dressing)
			{
				const double Started = FPlatformTime::Seconds();
				const FStaticMeshRenderData* Native = Source.GetStaticMesh()->GetRenderData();
				const bool bCanFitNative = Source.GetStaticMesh()->bAllowCPUAccess && Native && !Native->LODResources.IsEmpty();
				TArray<FProcMeshSection> Levels;
				Levels.SetNum(4);
				for (const FAcSandEntranceScatter& Part : Kit->Scatter)
				{
					const FStaticMeshRenderData* Donor = Part.Mesh ? Part.Mesh->GetRenderData() : nullptr;
					if (!Donor || !Part.Mesh->bAllowCPUAccess || Donor->LODResources.Num() != 4) { return false; }
					TArray<FTransform> Poses = Part.AuthoredPlacements;
					TArray<FVector> Accepted;
					for (const FAcSandEntranceRequest& Candidate : Part.NativeCandidates)
					{
						if (!bCanFitNative) { break; }
						if (Part.bRelief && Accepted.ContainsByPredicate([&Candidate](const FVector& Prior)
							{ return FVector::DistSquared2D(Prior, Candidate.Position) < 6400; })) { continue; }
						FTransform Pose = FTransform::Identity;
						if (Fit(Native->LODResources[0], Part, Candidate, Pose))
						{
							Poses.Add(Pose);
							if (Part.bRelief) { Accepted.Add(Candidate.Position); }
						}
					}
					for (const FTransform& Pose : Poses)
					{
						for (int32 Level = 0; Level < 4; ++Level) { AppendDonor(Levels[Level], Donor->LODResources[Level], Pose); }
					}
				}
				TArray<FMeshDescription> Descriptions;
				Descriptions.SetNum(4);
				TArray<const FMeshDescription*> Views;
				for (int32 Level = 0; Level < 4; ++Level)
				{
					if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Levels[Level], 1), Descriptions[Level])) { return false; }
					Views.Add(&Descriptions[Level]);
				}
				UMaterialInterface* Material = Kit->Bank->GetMaterial(0);
				Dressing = AcHoltburgDetailMesh::Create(Streamer ? static_cast<UObject*>(Streamer) : Source.GetOwner(), AcHoltburgDetailMesh::BuildRenderData(Views, 1), MakeArrayView(&Material, 1));
				if (!Dressing) { return false; }
				for (int32 Level = 0; Level < 4; ++Level)
				{
					Dressing->GetRenderData()->ScreenSize[Level].Default = Kit->Bank->GetRenderData()->ScreenSize[Level].Default;
				}
				if (Streamer && bCanFitNative)
				{
					Streamer->SandEntranceShell = Source.GetStaticMesh();
					Streamer->SandEntranceDressing = Dressing;
				}
				UE_LOG(LogAcWorldStream, Log, TEXT("Sand entrance dressing prepared in %.2f ms; source-local fit"),
					(FPlatformTime::Seconds() - Started) * 1000);
			}
			for (UStaticMesh* Mesh : {Kit->Bank.Get(), Kit->BankDetail.Get(), Dressing})
			{
				UStaticMeshComponent* Added = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
				if (!Added) { return false; }
				AcUtil::OptOutOfCameraCollision(*Added);
				Added->ComponentTags.Add(TEXT("MattekarSandEntrance"));
				Added->SetLightingChannels(Source.LightingChannels.bChannel0, Source.LightingChannels.bChannel1, Source.LightingChannels.bChannel2);
			}
			Finish = Kit->Rim;
		}
		else if (Identity == 0x05470001)
		{
			Source.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
			UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
			Source.ComponentTags.Add(TEXT("MattekarSandEntranceBound"));
			return true;
		}
		else if (Identity == 0x05470000)
		{
			Finish = Kit->Ramp;
			Source.ComponentTags.AddUnique(TEXT("MattekarSandEntranceExposedRamp"));
		}
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot) { UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Finish); }
		Source.ComponentTags.Add(TEXT("MattekarSandEntranceBound"));
		return true;
	}
};

bool AcSandEntrance::Attach(UStaticMeshComponent& Source, uint32 Identity, const TArray<uint32>* Surfaces)
{
	return FAcSandEntrance::Attach(Source, Identity, Surfaces);
}
