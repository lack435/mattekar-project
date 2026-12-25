#include "AcUploadedMeshComponent.h"

#include "DynamicMeshBuilder.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "ProceduralMeshComponent.h"
#include "RayTracingGeometry.h"
#include "RayTracingInstance.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshResources.h"

struct FAcUploadedMeshSection
{
	explicit FAcUploadedMeshSection(ERHIFeatureLevel::Type FeatureLevel)
		: VertexFactory(FeatureLevel, "FAcUploadedMeshSection")
	{
	}

	FStaticMeshVertexBuffers VertexBuffers;
	FDynamicMeshIndexBuffer32 IndexBuffer;
	FLocalVertexFactory VertexFactory;
	int32 VertexCount = 0;
	int32 TriangleCount = 0;
#if RHI_RAYTRACING
	/** Built by the first scene proxy made while ray tracing is on. */
	FRayTracingGeometry RayTracingGeometry;
#endif

	void Release_RenderThread()
	{
		VertexBuffers.PositionVertexBuffer.ReleaseResource();
		VertexBuffers.StaticMeshVertexBuffer.ReleaseResource();
		VertexBuffers.ColorVertexBuffer.ReleaseResource();
		IndexBuffer.ReleaseResource();
		VertexFactory.ReleaseResource();
#if RHI_RAYTRACING
		RayTracingGeometry.ReleaseResource();
#endif
	}
};

/** The vertex UProceduralMeshComponent's scene proxy makes from the same input. */
static FDynamicMeshVertex MakeVertex(const FProcMeshVertex& Source)
{
	FDynamicMeshVertex Vertex;
	Vertex.Position = FVector3f(Source.Position);
	Vertex.Color = Source.Color;
	Vertex.TextureCoordinate[0] = FVector2f(Source.UV0);
	Vertex.TextureCoordinate[1] = FVector2f(Source.UV1);
	Vertex.TextureCoordinate[2] = FVector2f(Source.UV2);
	Vertex.TextureCoordinate[3] = FVector2f(Source.UV3);
	Vertex.TangentX = Source.Tangent.TangentX;
	Vertex.TangentZ = Source.Normal;
	Vertex.TangentZ.Vector.W = Source.Tangent.bFlipTangentY ? -127 : 127;
	return Vertex;
}

static TSharedPtr<FAcUploadedMeshSection> UploadSection(
	const FProcMeshSection& Source, ERHIFeatureLevel::Type FeatureLevel)
{
	// The last owner may be the component or a scene proxy; the buffers always go on the render thread.
	TSharedPtr<FAcUploadedMeshSection> Section(new FAcUploadedMeshSection(FeatureLevel),
		[](FAcUploadedMeshSection* Released)
		{
			ENQUEUE_RENDER_COMMAND(AcReleaseUploadedMeshSection)([Released](FRHICommandListImmediate&)
			{
				Released->Release_RenderThread();
				delete Released;
			});
		});
	Section->VertexCount = Source.ProcVertexBuffer.Num();
	Section->TriangleCount = Source.ProcIndexBuffer.Num() / 3;
	Section->IndexBuffer.Indices = Source.ProcIndexBuffer;

	TArray<FDynamicMeshVertex> Vertices;
	Vertices.Reserve(Section->VertexCount);
	for (const FProcMeshVertex& Vertex : Source.ProcVertexBuffer)
	{
		Vertices.Add(MakeVertex(Vertex));
	}
	// This also queues the creation of the three vertex buffers and the vertex factory.
	Section->VertexBuffers.InitFromDynamicVertex(&Section->VertexFactory, Vertices, 4);
	BeginInitResource(&Section->IndexBuffer);
	ENQUEUE_RENDER_COMMAND(AcFreeUploadedMeshRam)([Section](FRHICommandListImmediate&)
	{
		// Creating a buffer copies its data, so nothing needs these arrays now.
		Section->VertexBuffers.PositionVertexBuffer.CleanUp();
		Section->VertexBuffers.StaticMeshVertexBuffer.CleanUp();
		Section->VertexBuffers.ColorVertexBuffer.CleanUp();
		Section->IndexBuffer.Indices.Empty();
	});
	return Section;
}

namespace
{
	struct FProxySection
	{
		TSharedPtr<FAcUploadedMeshSection> Uploaded;
		UMaterialInterface* Material = nullptr;
		bool bVisible = true;
	};

	/** UProceduralMeshComponent's scene proxy, on buffers it shares with the component. */
	class FAcUploadedMeshSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FAcUploadedMeshSceneProxy(const UAcUploadedMeshComponent& Component, TArray<FProxySection>&& InSections)
			: FPrimitiveSceneProxy(&Component)
			, Sections(MoveTemp(InSections))
			, MaterialRelevance(Component.GetMaterialRelevance(GetScene().GetShaderPlatform()))
		{
		}

		SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		void SetSectionVisible_RenderThread(int32 Index, bool bInVisible)
		{
			if (Sections.IsValidIndex(Index))
			{
				Sections[Index].bVisible = bInVisible;
			}
		}

		void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override
		{
#if RHI_RAYTRACING
			if (!IsRayTracingEnabled())
			{
				return;
			}
			for (const FProxySection& Section : Sections)
			{
				if (!Section.Uploaded || Section.Uploaded->RayTracingGeometry.IsInitialized())
				{
					continue;
				}
				FAcUploadedMeshSection& Uploaded = *Section.Uploaded;
				FRayTracingGeometryInitializer Initializer;
				Initializer.DebugName = GetOwnerName();
				Initializer.IndexBuffer = Uploaded.IndexBuffer.IndexBufferRHI;
				Initializer.TotalPrimitiveCount = Uploaded.TriangleCount;
				Initializer.GeometryType = RTGT_Triangles;
				Initializer.bFastBuild = true;
				Initializer.bAllowUpdate = false;
				FRayTracingGeometrySegment Segment;
				Segment.VertexBuffer = Uploaded.VertexBuffers.PositionVertexBuffer.VertexBufferRHI;
				Segment.MaxVertices = Uploaded.VertexCount;
				Segment.NumPrimitives = Uploaded.TriangleCount;
				Initializer.Segments.Add(Segment);
				Uploaded.RayTracingGeometry.SetInitializer(Initializer);
				Uploaded.RayTracingGeometry.InitResource(RHICmdList);
			}
#endif
		}

		void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily,
			uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			const bool bWireframe = AllowDebugViewmodes() && ViewFamily.EngineShowFlags.Wireframe;
			FColoredMaterialRenderProxy* WireframeMaterial = nullptr;
			if (bWireframe)
			{
				WireframeMaterial = new FColoredMaterialRenderProxy(
					GEngine->WireframeMaterial ? GEngine->WireframeMaterial->GetRenderProxy() : nullptr,
					FLinearColor(0.0f, 0.5f, 1.0f));
				Collector.RegisterOneFrameMaterialProxy(WireframeMaterial);
			}
			for (const FProxySection& Section : Sections)
			{
				if (!Section.Uploaded || !Section.bVisible)
				{
					continue;
				}
				for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
				{
					if ((VisibilityMap & (1u << ViewIndex)) == 0)
					{
						continue;
					}
					FMeshBatch& Mesh = Collector.AllocateMesh();
					FillBatch(Mesh, Section, Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>(),
						Collector.GetRHICommandList());
					Mesh.bWireframe = bWireframe;
					if (WireframeMaterial)
					{
						Mesh.MaterialRenderProxy = WireframeMaterial;
					}
					Collector.AddMesh(ViewIndex, Mesh);
				}
			}
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (VisibilityMap & (1u << ViewIndex))
				{
					RenderBounds(Collector.GetPDI(ViewIndex), ViewFamily.EngineShowFlags, GetBounds(), IsSelected());
				}
			}
#endif
		}

		FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bShadowRelevance = IsShadowCast(View);
			Result.bDynamicRelevance = true;
			Result.bRenderInMainPass = ShouldRenderInMainPass();
			Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
			Result.bRenderCustomDepth = ShouldRenderCustomDepth();
			Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
			MaterialRelevance.SetPrimitiveViewRelevance(Result);
			Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
			return Result;
		}

		bool CanBeOccluded() const override
		{
			return !MaterialRelevance.bDisableDepthTest;
		}

		uint32 GetMemoryFootprint() const override
		{
			return sizeof(*this) + GetAllocatedSize() + Sections.GetAllocatedSize();
		}

#if RHI_RAYTRACING
		bool IsRayTracingRelevant() const override { return true; }
		bool HasRayTracingRepresentation() const override { return true; }

		void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
		{
			// The engine's own switch for procedural meshes covers these too.
			static const TConsoleVariableData<int32>* const Included =
				IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.ProceduralMeshes"));
			if (Included && Included->GetValueOnRenderThread() == 0)
			{
				return;
			}
			const TConstArrayView<const FSceneView*> Views = Collector.GetViews();
			const uint32 VisibilityMap = Collector.GetVisibilityMap();
			const int32 FirstView = FMath::CountTrailingZeros(VisibilityMap);
			if (!Views.IsValidIndex(FirstView))
			{
				return;
			}
			for (const FProxySection& Section : Sections)
			{
				if (!Section.Uploaded || !Section.bVisible || !Section.Uploaded->RayTracingGeometry.IsValid())
				{
					continue;
				}
				FMeshBatch Mesh;
				FillBatch(Mesh, Section, Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>(),
					Collector.GetRHICommandList());
				Mesh.SegmentIndex = 0;
				Mesh.CastRayTracedShadow = IsShadowCast(Views[FirstView]);

				FRayTracingInstance Instance;
				Instance.Geometry = &Section.Uploaded->RayTracingGeometry;
				Instance.InstanceTransforms.Add(GetLocalToWorld());
				Instance.Materials.Add(Mesh);
				for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
				{
					if (VisibilityMap & (1u << ViewIndex))
					{
						Collector.AddRayTracingInstance(ViewIndex, Instance);
					}
				}
			}
		}
#endif

	private:
		void FillBatch(FMeshBatch& OutMesh, const FProxySection& Section,
			FDynamicPrimitiveUniformBuffer& OutUniformBuffer, FRHICommandListBase& RHICmdList) const
		{
			const FAcUploadedMeshSection& Uploaded = *Section.Uploaded;
			FPrimitiveUniformShaderParametersBuilder Builder;
			BuildUniformShaderParameters(Builder);
			OutUniformBuffer.Set(RHICmdList, Builder);

			OutMesh.VertexFactory = &Uploaded.VertexFactory;
			OutMesh.MaterialRenderProxy = Section.Material->GetRenderProxy();
			OutMesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
			OutMesh.Type = PT_TriangleList;
			OutMesh.DepthPriorityGroup = SDPG_World;
			OutMesh.bCanApplyViewModeOverrides = false;
			FMeshBatchElement& Element = OutMesh.Elements[0];
			Element.IndexBuffer = &Uploaded.IndexBuffer;
			Element.PrimitiveUniformBufferResource = &OutUniformBuffer.UniformBuffer;
			Element.FirstIndex = 0;
			Element.NumPrimitives = Uploaded.TriangleCount;
			Element.MinVertexIndex = 0;
			Element.MaxVertexIndex = Uploaded.VertexCount - 1;
		}

		TArray<FProxySection> Sections;
		FMaterialRelevance MaterialRelevance;
	};
}

UAcUploadedMeshComponent::UAcUploadedMeshComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
}

void UAcUploadedMeshComponent::SetSection(int32 Index, const FProcMeshSection& Section)
{
	if (Index >= Sections.Num())
	{
		Sections.SetNum(Index + 1);
	}
	FSectionSlot& Slot = Sections[Index];
	Slot = FSectionSlot();
	Slot.LocalBox = Section.SectionLocalBox;
	Slot.bVisible = Section.bSectionVisible;
	if (!Section.ProcVertexBuffer.IsEmpty() && !Section.ProcIndexBuffer.IsEmpty())
	{
		const UWorld* World = GetWorld();
		Slot.Uploaded = UploadSection(Section, World ? World->GetFeatureLevel() : GMaxRHIFeatureLevel);
		Slot.TriangleCount = Section.ProcIndexBuffer.Num() / 3;
	}
	UpdateLocalBounds();
	MarkRenderStateDirty();
}

void UAcUploadedMeshComponent::ClearSection(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		Sections[Index] = FSectionSlot();
		UpdateLocalBounds();
		MarkRenderStateDirty();
	}
}

void UAcUploadedMeshComponent::SetSectionVisible(int32 Index, bool bInVisible)
{
	if (!Sections.IsValidIndex(Index))
	{
		return;
	}
	Sections[Index].bVisible = bInVisible;
	if (SceneProxy)
	{
		FAcUploadedMeshSceneProxy* Proxy = static_cast<FAcUploadedMeshSceneProxy*>(SceneProxy);
		ENQUEUE_RENDER_COMMAND(AcUploadedMeshSectionVisible)([Proxy, Index, bInVisible](FRHICommandListImmediate&)
		{
			Proxy->SetSectionVisible_RenderThread(Index, bInVisible);
		});
	}
}

FBox UAcUploadedMeshComponent::GetSectionBox(int32 Index) const
{
	return Sections.IsValidIndex(Index) ? Sections[Index].LocalBox : FBox(ForceInit);
}

int32 UAcUploadedMeshComponent::GetSectionTriangleCount(int32 Index) const
{
	return Sections.IsValidIndex(Index) ? Sections[Index].TriangleCount : 0;
}

FPrimitiveSceneProxy* UAcUploadedMeshComponent::CreateSceneProxy()
{
	TArray<FProxySection> ProxySections;
	ProxySections.Reserve(Sections.Num());
	for (int32 Index = 0; Index < Sections.Num(); ++Index)
	{
		FProxySection& Section = ProxySections.AddDefaulted_GetRef();
		Section.Uploaded = Sections[Index].Uploaded;
		Section.bVisible = Sections[Index].bVisible;
		Section.Material = GetMaterial(Index);
		if (!Section.Material)
		{
			Section.Material = UMaterial::GetDefaultMaterial(MD_Surface);
		}
	}
	return new FAcUploadedMeshSceneProxy(*this, MoveTemp(ProxySections));
}

FBoxSphereBounds UAcUploadedMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBoxSphereBounds Result(LocalBounds.TransformBy(LocalToWorld));
	Result.BoxExtent *= BoundsScale;
	Result.SphereRadius *= BoundsScale;
	return Result;
}

int32 UAcUploadedMeshComponent::GetNumMaterials() const
{
	return Sections.Num();
}

void UAcUploadedMeshComponent::UpdateLocalBounds()
{
	FBox Box(ForceInit);
	for (const FSectionSlot& Slot : Sections)
	{
		Box += Slot.LocalBox;
	}
	LocalBounds = Box.IsValid ? FBoxSphereBounds(Box) : FBoxSphereBounds(ForceInit);
	UpdateBounds();
	MarkRenderTransformDirty();
}
