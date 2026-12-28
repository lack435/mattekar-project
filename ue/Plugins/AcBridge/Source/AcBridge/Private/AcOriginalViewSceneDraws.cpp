#include "AcOriginalViewSceneDraws.h"
#include "AcOriginalViewDrawReport.h"
#include "AcOriginalViewPicking.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcDatMesh.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcOriginalViewIndoorLighting.h"
#include "AcOriginalViewPlacedClipmaps.h"
#include "AcOriginalViewScene.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcWorldStreamer.h"
#include "Algo/StableSort.h"
#include "ConvexVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcParticleDegradeMath.h"
#include "Util/AcParticleFacingMath.h"

namespace AcOriginalViewScenePrivate
{
#if WITH_DEV_AUTOMATION_TESTS
void AuditDrawnMeshArchive(const FAcRuntimeContentArchive* Archive, uint32 Model, uint32 Variant,
	int32 DrawCountBefore, AcOriginalView::FFrame& OutFrame)
{
	if (OutFrame.Draws.Num() == DrawCountBefore)
	{
		return;
	}
	const FString* Path = Archive ? Archive->FindRecordArchivePath(EAcRuntimeContentKind::StaticMesh, Model, Variant) : nullptr;
	if (Path && !Path->IsEmpty())
	{
		OutFrame.MeshArchives.AddUnique(*Path);
	}
	else
	{
		OutFrame.UnexpectedAssets.AddUnique(FString::Printf(TEXT("Mesh %08X variant %08X has no archive record"), Model, Variant));
	}
}

void AppendUnexpectedFrameAssets(TConstArrayView<FString> Unresolved, TConstArrayView<FString> MeshArchives,
	TArray<FString>& OutAssets)
{
	OutAssets.Append(Unresolved);
	static const TCHAR* const DatMeshArchives[] = {
		TEXT("runtime-bound-mesh-corpus.accontent"),
		TEXT("runtime-envcell-shapes.accontent"),
		TEXT("runtime-original-view-entities.accontent"),
		TEXT("runtime-original-view-scenery.accontent"),
		TEXT("runtime-original-view-sky.accontent"),
		TEXT("runtime-particle-meshes.accontent"),
	};
	for (const FString& Archive : MeshArchives)
	{
		const FString Filename = FPaths::GetCleanFilename(Archive);
		bool bInstalledDatArt = false;
		for (const TCHAR* Expected : DatMeshArchives)
		{
			if (Filename == Expected)
			{
				const FString Installed = AcUtil::AcLooseArtifactPath(Expected);
				bInstalledDatArt = !Installed.IsEmpty() && FPaths::IsSamePath(Archive, Installed);
				break;
			}
		}
		if (!bInstalledDatArt)
		{
			OutAssets.AddUnique(FString::Printf(TEXT("Original View mesh archive outside installed DAT art: %s"), *Filename));
		}
	}
}
#endif

void NoteDroppedScriptParticles(const TCHAR* Reason, uint32 OwnerId, uint32 ScriptId, uint32 InfoId, uint32 GfxId)
{
	// A shipped build has no console for ReportObject, so its log names the drop (#7430). One
	// line per reason every ten seconds; the rest are counted into the next line.
	struct FReasonLog
	{
		double LastSeconds = -1.0e9;
		uint32 Suppressed = 0;
	};
	// Each reason is a string literal, so its address names it.
	static TMap<UPTRINT, FReasonLog> Logs;
	FReasonLog& Log = Logs.FindOrAdd(reinterpret_cast<UPTRINT>(Reason));
	const double Now = FPlatformTime::Seconds();
	if (Now - Log.LastSeconds < 10.0)
	{
		++Log.Suppressed;
		return;
	}
	UE_LOG(LogAcBridge, Log, TEXT("Original View dropped script particles (%s): owner=%08X script=%08X info=%08X gfx=%08X, %u more since the last report"),
		Reason, OwnerId, ScriptId, InfoId, GfxId, Log.Suppressed);
	Log.LastSeconds = Now;
	Log.Suppressed = 0;
}

FVector3f OriginalViewPackedColor(uint32 Argb)
{
	const FColor Color(Argb);
	return FVector3f(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f);
}

FVector3f OriginalViewTerrainAmbient(uint32 SourceColor, float AmbientLevel, const FVector3f& LightDirection)
{
	return OriginalViewPackedColor(SourceColor) * FMath::Max(0.0f, AmbientLevel - 0.2f * LightDirection.Size());
}

void ApplyNativeEnvironment(const FAcNativeEnvironment& Environment, AcOriginalView::FFrame& OutFrame)
{
	OutFrame.ObjectAmbient = OriginalViewPackedColor(Environment.AmbientColor);
	OutFrame.TerrainAmbient = OriginalViewTerrainAmbient(Environment.AmbientSourceColor, Environment.AmbientLevel,
		OutFrame.LightDirection);
	OutFrame.FogColor = OriginalViewPackedColor(Environment.FogColor);
	OutFrame.FogRangeCentimeters = FVector2f(Environment.FogNearMeters, Environment.FogFarMeters) * AcUtil::AcToUe;
	OutFrame.bFogsSky = Environment.bFogsSky;
}

static constexpr uint32 OriginalViewAdditiveSurface = 0x10000u;

static void BindOriginalViewSurface(const FAcRuntimeMaterialBindingData& Material,
	const UTexture2D* Texture, AcOriginalView::FDraw& OutDraw)
{
	using namespace AcOriginalView;
	OutDraw.Color = Material.TextureSourceId == 0
		? OriginalViewPackedColor(Material.ColorArgb) : FVector3f::OneVector;
	OutDraw.Opacity = FMath::Clamp(1.0f - Material.Translucency, 0.0f, 1.0f);
	constexpr uint32 ModulateDiffuse = 0x20u;
	OutDraw.Diffuse = (Material.SurfaceType & ModulateDiffuse) != 0 ? Material.Diffuse : 1.0f;
	OutDraw.Emissive = FMath::Clamp(Material.Luminosity, 0.0f, 16.0f);
	if (Texture && Texture->GetResource())
	{
		OutDraw.Texture = &Texture->TextureReference;
	}
	const bool bInverse = (Material.SurfaceType & 0x200u) != 0;
	const bool bAdditive = (Material.SurfaceType & OriginalViewAdditiveSurface) != 0;
	const bool bSourceAlpha = (Material.SurfaceType & 0x100u) != 0;
	OutDraw.bRecoverSourceAlpha = OutDraw.Texture != nullptr && (Material.TextureFlags & 1u) != 0;
	if (Material.BlendMode == EAcRuntimeMaterialBlendMode::Masked)
	{
		// The archive exposes coverage alpha. Preserve the covered texels in the
		// base draw while the retail clipmap's extra deferred pass is absent.
		OutDraw.AlphaReference = Material.TextureSourceId != 0 ? 100 : 200;
	}
	else if (bAdditive)
	{
		OutDraw.Blend = bInverse ? EBlend::AdditiveInverseAlpha
			: (bSourceAlpha ? EBlend::AdditiveAlpha : EBlend::Additive);
	}
	else if (Material.BlendMode == EAcRuntimeMaterialBlendMode::Translucent)
	{
		OutDraw.Blend = bInverse ? EBlend::InverseAlpha : EBlend::Alpha;
	}
	if (Material.BlendMode != EAcRuntimeMaterialBlendMode::Masked && OutDraw.Blend != EBlend::Opaque)
	{
		OutDraw.bWriteDepth = false;
		OutDraw.DeferredQueue = 2;
	}
}

static const TCHAR* ParticleBlendRejection(EAcRuntimeMaterialBlendMode AuthoredBlend, AcOriginalView::EBlend Blend)
{
	if (AuthoredBlend == EAcRuntimeMaterialBlendMode::Masked)
	{
		return TEXT("filtered: Masked blend");
	}
	switch (Blend)
	{
	case AcOriginalView::EBlend::Opaque: return TEXT("filtered: Opaque blend");
	case AcOriginalView::EBlend::Additive: return TEXT("filtered: Additive blend");
	case AcOriginalView::EBlend::AdditiveInverseAlpha: return TEXT("filtered: AdditiveInverseAlpha blend");
	case AcOriginalView::EBlend::InverseAlpha: return TEXT("filtered: InverseAlpha blend");
	default: return TEXT("filtered: unsupported blend");
	}
}

void AppendOriginalViewGeometry(const UStaticMesh& Mesh, const FTransform& Transform,
	const FVector& Camera, AcOriginalView::FFrame& OutFrame, uint32& OutMissingDraws,
	TFunctionRef<bool(int32, FAcRuntimeMaterialBindingData&, UTexture2D*&, AcOriginalView::FDraw&)> ResolveSurface,
	const FOriginalViewRoomLighting* Room, const FSkyDraw* Sky, bool bSceneryArchive,
	const FParticleDraw* Particle, const FOriginalViewObjectTextures* ObjectTextures,
	const AcOriginalView::FEntityDraw* Entity, const AcOriginalView::FDetailTexture* Detail)
{
	using namespace AcOriginalView;
	FParticleEmitterDrawReport* const Report = Particle ? Particle->Report : nullptr;
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!Mesh.bAllowCPUAccess || !RenderData || RenderData->LODResources.IsEmpty())
	{
		if (Report) { Report->Reject(TEXT("filtered: no CPU mesh geometry")); }
		++OutMissingDraws;
		return;
	}
	const FStaticMeshLODResources& Geometry = RenderData->LODResources[0];
	const FIndexArrayView Indices = Geometry.IndexBuffer.GetArrayView();
	const FPositionVertexBuffer& Positions = Geometry.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Attributes = Geometry.VertexBuffers.StaticMeshVertexBuffer;
	if (Indices.Num() == 0 || Attributes.GetNumTexCoords() == 0)
	{
		if (Report) { Report->Reject(TEXT("filtered: empty mesh geometry")); }
		++OutMissingDraws;
		return;
	}
	for (const FStaticMeshSection& Section : Geometry.Sections)
	{
		FAcRuntimeMaterialBindingData Binding;
		UTexture2D* Texture = nullptr;
		FDraw Draw;
		if (Section.NumTriangles == 0)
		{
			if (Report) { Report->Reject(TEXT("filtered: empty section")); }
			continue;
		}
		if (!ResolveSurface(Section.MaterialIndex, Binding, Texture, Draw)
			|| (Binding.TextureSourceId != 0 && (!Texture || !Texture->GetResource())))
		{
			if (Report) { Report->Reject(TEXT("filtered: surface or texture unavailable")); }
			++OutMissingDraws;
			continue;
		}
		constexpr uint32 ImageSurface = 0x2u;
		bool bUsesAuthoredBc1 = Draw.bRetailObjectMipLimit;
		if (ObjectTextures && Binding.SurfaceType == ImageSurface &&
			Binding.TextureVariant == 0 && Binding.Translucency == 0.0f)
		{
			if (UTexture2D* AuthoredTexture = ObjectTextures->Scenery.FindObjectTexture(
				Binding.TextureSourceId, ObjectTextures->Pending);
				AuthoredTexture && AuthoredTexture->GetResource())
			{
				const EPixelFormat Format = AuthoredTexture->GetPixelFormat();
				// The scenery archive's object textures: BC1, or BGRA8 for an indexed image, indoors and out (#5568).
				if (Format == PF_DXT1 || Format == PF_B8G8R8A8)
				{
					Texture = AuthoredTexture;
					bUsesAuthoredBc1 = Format == PF_DXT1;
					// The queued draw uses the texture's embedded resource reference.
					ObjectTextures->Pins.Pin(*AuthoredTexture);
				}
			}
		}
		BindOriginalViewSurface(Binding, Texture, Draw);
		Draw.bEnvironmentTexture = Texture && !Sky && !Particle;
		// Static source-alpha cards keep their authored reverse winding. Retail culls
		// clockwise faces when the deferred batch is drawn, including indoor webs.
		const bool bDeferredStaticAlpha = Room && !Entity && !Particle && Draw.Blend == EBlend::Alpha;
		bool bDeferredDirectionalLighting = bDeferredStaticAlpha;
		if (bDeferredStaticAlpha)
		{
			Draw.bCullClockwise = true;
		}
		if (Entity)
		{
			const AcOriginalViewEntityPart& Part = *Entity->Part;
			Draw.EntityObjectId = Part.object_id;
			// The entity archive emits authored front and back faces separately.
			Draw.bCullClockwise = true;
			if (FMath::IsFinite(Part.diffuse))
			{
				Draw.Diffuse *= Part.diffuse;
			}
			if (FMath::IsFinite(Part.luminosity))
			{
				Draw.Emissive += Part.luminosity;
			}
			const float PartOpacity = Part.translucency > 0.0f ? 1.0f - FMath::Min(Part.translucency, 1.0f) : 1.0f;
			const float EntityOpacity = PartOpacity * Entity->CameraOpacity;
			if (EntityOpacity < 1.0f)
			{
				Draw.Opacity *= EntityOpacity;
				if (Draw.Blend == EBlend::Opaque)
				{
					Draw.Blend = EBlend::Alpha;
					Draw.bWriteDepth = false;
					Draw.DeferredQueue = 2;
					bDeferredDirectionalLighting = Draw.AlphaReference == 0;
				}
			}
		}
		// Clip-map textures carry the coverage for world particles such as acid
		// drips. Blend it with the lifetime opacity without testing the faded alpha.
		if (Particle && !Particle->bSky && (Binding.SurfaceType & ClipmapSurface) != 0 &&
			Binding.BlendMode == EAcRuntimeMaterialBlendMode::Masked)
		{
			Draw.Blend = EBlend::Alpha;
			Draw.AlphaReference = 0;
		}
		// Retail draws an additive-alone particle surface ONE/ONE (re/wire/original-view-rendering.md): static flames
		// and glow cards, and the scripted ones too -- a Life Stone attune's sparks, hit impacts (#7429, #7430).
		const bool bAdditiveParticle = Particle && Draw.Blend == EBlend::Additive;
		if (Particle && Draw.Blend != EBlend::AdditiveAlpha && Draw.Blend != EBlend::Alpha && !bAdditiveParticle)
		{
			if (Report)
			{
				Report->Reject(ParticleBlendRejection(Binding.BlendMode, Draw.Blend));
			}
			continue;
		}
		Draw.bRetailObjectMipLimit = bUsesAuthoredBc1;
		const bool bUsesPlacedClipmap = (Binding.TextureVariant & PlacedClipmapTextureVariant) != 0;
		const bool bUsesAuthoredClipmap = (bSceneryArchive || bUsesPlacedClipmap) &&
			(Binding.SurfaceType & ClipmapSurface) != 0 && Texture && Texture->GetPixelFormat() == PF_DXT5;
		const bool bDeferredClipmap = (bUsesAuthoredClipmap || bUsesPlacedClipmap) && Binding.SurfaceType == ClipmapSurface;
		const bool bExtraClipmapPass = bDeferredClipmap && OutFrame.bMultiPassAlpha;
		if (bDeferredClipmap)
		{
			Draw.AlphaReference = 200;
			Draw.Blend = EBlend::PremultipliedAlpha;
			Draw.DeferredQueue = bExtraClipmapPass ? 0 : 1;
			Draw.bWriteDepth = true;
			Draw.bRetailClipmapSampling = bUsesAuthoredClipmap;
			// Retail draws its deferred clip-map batches with clockwise culling, so a foliage
			// card shows only its front face (re/wire/original-view-rendering.md).
			Draw.bCullClockwise = true;
		}
		// Retail clamps a clip-map slot unless a polygon that names it asks for wrap. Across the retail portal DAT
		// that bit is set exactly where the slot's UVs leave the unit square, so the UVs below decide.
		// Room shells and entities bring their own address.
		const bool bOutdoorStatic = bSceneryArchive || (!Room && !Entity && !Sky);
		const bool bClipmapSlot = bUsesPlacedClipmap || (bOutdoorStatic && Binding.SurfaceType == ClipmapSurface);
		const bool bAddressFollowsUvs = bClipmapSlot || Particle;
		if (bClipmapSlot)
		{
			Draw.bClampTexture = true;
		}
		// Actor fog belongs to the viewer's rooms. An outdoor static seen through a doorway keeps the landscape's.
		if (bUsesPlacedClipmap && Room && OutFrame.bActorFogValid)
		{
			Draw.Fog = EFogSource::Actor;
		}
		if (Sky)
		{
			Draw.SkyLayer = Sky->Layer;
			if (Sky->CloudLighting.IsSet())
			{
				Draw.Diffuse = Sky->CloudLighting->Diffuse;
				Draw.Emissive = Sky->CloudLighting->Emissive;
			}
			if (Sky->bMovingCloud && Sky->ScheduledOpacity.IsSet())
			{
				// The realized cloud uses source alpha over the dome. A scheduled
				// translucency replaces the authored surface value.
				Draw.Blend = EBlend::Alpha;
				Draw.Opacity = Sky->ScheduledOpacity.GetValue();
			}
			else
			{
				// UseTime applies SetTranslucency to the object, replacing the surface
				// value. Keep its authored blend mode (rain is additive over black).
				Draw.Opacity = Sky->ScheduledOpacity.Get(Draw.Opacity);
			}
			if (Draw.Blend == EBlend::Additive || Draw.Blend == EBlend::AdditiveAlpha ||
				Draw.Blend == EBlend::AdditiveInverseAlpha)
			{
				Draw.Fog = EFogSource::Disabled;
			}
			Draw.DeferredQueue = 0;
		}
		Draw.FirstVertex = static_cast<uint32>(OutFrame.Vertices.Num());
		Draw.TriangleCount = Section.NumTriangles;
		if (Room)
		{
			Draw.Windows = Entity && Entity->UsesWholePartAdmission() ? FPortalWindowRange{} : Room->Windows;
			// The deferred draw restores its material and uses the installed directional light.
			Draw.bPrelit = !bUsesPlacedClipmap && !bDeferredDirectionalLighting;
		}
		if (Particle)
		{
			Draw.Windows = Particle->Windows;
			Draw.Opacity *= Particle->Opacity;
			// World cards use the ambient, directional light and authored luminosity.
			// The sky pass supplies full ambient through its own draw layer.
			Draw.bParticle = true;
			// A card that spans one texture tile clamps at its edges, as the measured Flame Bolt impact does.
			Draw.bClampTexture = true;
			Draw.bWriteDepth = false;
			if (Draw.Blend == EBlend::AdditiveAlpha || bAdditiveParticle)
			{
				Draw.Fog = EFogSource::Disabled;
			}
			Draw.DeferredQueue = Particle->bSky ? 0 : 2;
			if (Particle->bSky)
			{
				Draw.SkyLayer = ESkyLayer::Particle;
			}
			if (Texture)
			{
				// The queued draw uses the texture's embedded resource reference after this cache turn.
				Particle->Textures.Pin(*Texture);
			}
		}
		const bool bFlipStoredTextureV = !bUsesAuthoredClipmap && !bUsesAuthoredBc1;
		const uint32 End = Section.FirstIndex + Section.NumTriangles * 3;
		for (uint32 Element = Section.FirstIndex; Element < End; ++Element)
		{
			const uint32 Index = Indices[Element];
			FVertex& Vertex = OutFrame.Vertices.AddDefaulted_GetRef();
			Vertex.CameraRelativePosition = FVector3f(Transform.TransformPosition(
				FVector(Positions.VertexPosition(Index))) - Camera);
			Vertex.Normal = FVector3f(Transform.TransformVectorNoScale(
				FVector(Attributes.VertexTangentZ(Index))).GetSafeNormal());
			Vertex.TextureCoordinate = Attributes.GetVertexUV(Index, 0);
			// Clip-map sections and particle cards with tiled UVs use the wrapping sampler. A hit
			// splatter's triangle (GfxObj 0x010014E3) spans U 0.69..2.31 and samples only edge texels when
			// clamped (#7430).
			if (bAddressFollowsUvs && Draw.bClampTexture &&
				(!FMath::IsWithinInclusive(Vertex.TextureCoordinate.X, 0.0f, 1.0f) ||
				 !FMath::IsWithinInclusive(Vertex.TextureCoordinate.Y, 0.0f, 1.0f)))
			{
				Draw.bClampTexture = false;
			}
			if (Sky)
			{
				Vertex.TextureCoordinate += Sky->Offset;
			}
			// Native compressed blocks keep the authored texel order.
			if (bFlipStoredTextureV)
			{
				Vertex.TextureCoordinate.Y = 1.0f - Vertex.TextureCoordinate.Y;
			}
			if (Room && Draw.bPrelit)
			{
				Vertex.PrelitDiffuse = LightIndoorVertex(Vertex, Draw, Room->Ambient,
					Room->DeviceLights, Room->StaticLights);
			}
		}
		OutFrame.Draws.Add(Draw);
		if (bExtraClipmapPass)
		{
			FDraw Edge = Draw;
			Edge.AlphaReference = 0;
			Edge.Blend = EBlend::Alpha;
			Edge.bWriteDepth = false;
			Edge.DeferredQueue = 1;
			OutFrame.Draws.Add(Edge);
		}
		if (Detail && Detail->Texture && Texture && Draw.Blend == EBlend::Opaque && Draw.AlphaReference == 0)
		{
			FDraw DetailDraw = Draw;
			DetailDraw.Texture = Detail->Texture;
			// The detail image keeps the DAT's row order. Negative V reverses a flip in the
			// base coordinate because the detail sampler wraps an integral number of repeats.
			DetailDraw.TextureScale = FVector2f(Detail->Tiling, bFlipStoredTextureV ? -Detail->Tiling : Detail->Tiling);
			DetailDraw.Blend = EBlend::Detail;
			DetailDraw.bClampTexture = false;
			DetailDraw.bEnvironmentTexture = false;
			DetailDraw.bRetailObjectMipLimit = false;
			DetailDraw.bRecoverSourceAlpha = false;
			OutFrame.Draws.Add(DetailDraw);
		}
#if WITH_DEV_AUTOMATION_TESTS
		if (!Mesh.HasAnyFlags(RF_Transient))
		{
			OutFrame.UnexpectedAssets.AddUnique(Mesh.GetPathName());
		}
		if (Texture && !Texture->HasAnyFlags(RF_Transient))
		{
			OutFrame.UnexpectedAssets.AddUnique(Texture->GetPathName());
		}
#endif
	}
}

static const UStaticMesh* ResolveOriginalViewMesh(UAcRuntimeContentCacheDomain& Cache,
	uint32 Model, uint32 Variant, uint32& OutPending, uint32& OutMissing)
{
	const UStaticMesh* Mesh = Cache.FindBoundStaticMesh(Model, Variant);
	if (!Mesh)
	{
		if (Cache.RequestBoundStaticMesh(Model, Variant) && Cache.IsRequestPending(Model, Variant))
		{
			++OutPending;
		}
		else if (!Cache.IsStaticMeshEmptyByDesign(Model, Variant))
		{
			++OutMissing;
		}
	}
	return Mesh;
}

static FOriginalViewRoomLighting SelectOriginalViewMeshLights(const UStaticMesh& Mesh,
	const FTransform& Transform, const FVector& Camera, const FOriginalViewRoomLighting& Room,
	TArray<AcOriginalView::FLocalLight, TInlineAllocator<AcOriginalView::MaxIndoorDeviceLights>>& OutNearby)
{
	const FBoxSphereBounds Bounds = Mesh.GetBounds().TransformBy(Transform);
	const FVector3f BoundsCenter(Bounds.Origin - Camera);
	const float RadiusMeters = static_cast<float>(Bounds.SphereRadius / AcUtil::AcToUe);
	const auto SelectLights = [&](TConstArrayView<AcOriginalView::FLocalLight> Lights)
	{
		for (const AcOriginalView::FLocalLight& Light : Lights)
		{
			if (OutNearby.Num() == AcOriginalView::MaxIndoorDeviceLights)
			{
				break;
			}
			const float DistanceSquared = FVector3f::DistSquared(Light.Position, BoundsCenter) /
				FMath::Square(AcUtil::AcToUe);
			const float Reach = Light.Falloff + RadiusMeters;
			if (Light.Type != EAcSetupLightType::Point || DistanceSquared - FMath::Square(Reach) < 0.0002f)
			{
				OutNearby.Add(Light);
			}
		}
	};
	SelectLights(Room.DeviceLights);
	SelectLights(Room.StaticLights);
	return {Room.Windows, Room.Ambient, OutNearby, {}};
}

static bool IsOriginalViewMeshVisible(const UStaticMesh& Mesh, const FTransform& Transform,
	const FVector& Camera, const FConvexVolume& Frustum)
{
	const FBox Bounds = Mesh.GetBoundingBox().TransformBy(Transform.ToMatrixWithScale());
	return !Bounds.IsValid || Frustum.IntersectBox(Bounds.GetCenter() - Camera, Bounds.GetExtent());
}

void AppendOriginalViewMesh(UAcRuntimeContentCacheDomain& Cache,
	const FOriginalViewPlacement& Placement, const FVector& Camera, AcOriginalView::FFrame& OutFrame,
	uint32& OutPending, uint32& OutMissing, const FOriginalViewRoomLighting* Room,
	const FSkyDraw* Sky, const FConvexVolume* VisibleFrustum, bool bSceneryArchive,
	const FOriginalViewObjectTextures* ObjectTextures,
	const FOriginalViewPlacedTextures* PlacedTextures, UAcWorldStreamer* WorldStreamer)
{
	const FAcDatMesh* DatMesh = nullptr;
	const bool bChangedModel = WorldStreamer && WorldStreamer->IsChangedModel(Placement.Model);
	if (WorldStreamer && (bChangedModel || (Placement.bDatPlacement && !Cache.ContainsBoundStaticMesh(Placement.Model, 0) &&
			!Cache.IsStaticMeshEmptyByDesign(Placement.Model, 0))))
	{
		DatMesh = WorldStreamer->ResolveDatOutdoorMesh(Placement.Model);
	}
	// The prepared mesh of a changed model is never drawn, even if its current one is unusable.
	const UStaticMesh* Mesh = DatMesh ? DatMesh->GetMesh() : bChangedModel ? nullptr :
		ResolveOriginalViewMesh(Cache, Placement.Model, 0, OutPending, OutMissing);
	if (!Mesh || (VisibleFrustum && !IsOriginalViewMeshVisible(*Mesh, Placement.Transform, Camera, *VisibleFrustum)))
	{
		return;
	}
	if (Room && Room->bAdmitWhole)
	{
		const FBoxSphereBounds Bounds = Mesh->GetBounds().TransformBy(Placement.Transform);
		if (!AcOriginalView::IntersectsPortalWindows(OutFrame, Room->Windows, FVector3f(Bounds.Origin - Camera),
			static_cast<float>(Bounds.SphereRadius)))
		{
			return;
		}
	}
	TArray<AcOriginalView::FLocalLight, TInlineAllocator<AcOriginalView::MaxIndoorDeviceLights>> Nearby;
	FOriginalViewRoomLighting Lighting = Room
		? SelectOriginalViewMeshLights(*Mesh, Placement.Transform, Camera, *Room, Nearby) : FOriginalViewRoomLighting{};
	if (Room && Room->bAdmitWhole)
	{
		Lighting.Windows = {};
	}
#if WITH_DEV_AUTOMATION_TESTS
	const int32 DrawCountBefore = OutFrame.Draws.Num();
#endif
	AppendOriginalViewGeometry(*Mesh, Placement.Transform, Camera, OutFrame, OutMissing,
		[&](int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, AcOriginalView::FDraw& OutDraw)
		{
			const bool bResolved = DatMesh ? DatMesh->FindSurface(Slot, OutBinding, OutTexture) :
				Cache.FindBoundStaticMeshSurface(Placement.Model, Slot, OutBinding, OutTexture);
			if (!bResolved)
			{
				return false;
			}
			OutDraw.FixtureObjectId = Placement.ObjectId;
			// Cull opaque building and room back faces before they claim depth. A
			// solid underside can overlap the textured room floor at the same height.
			OutDraw.bCullClockwise = (Placement.bBuilding || Room || DatMesh)
				&& OutBinding.BlendMode == EAcRuntimeMaterialBlendMode::Opaque;
			if (DatMesh && OutTexture && ObjectTextures)
			{
				ObjectTextures->Pins.Pin(*OutTexture);
			}
			if (!DatMesh && PlacedTextures)
			{
				if (UTexture2D* Clipmap = AcOriginalView::FindPlacedClipmapTexture(Cache, OutBinding,
					PlacedTextures->bPreferStandardDetail, OutPending))
				{
					OutTexture = Clipmap;
					PlacedTextures->Pins.Pin(*Clipmap);
				}
			}
			return true;
		}, Room ? &Lighting : nullptr, Sky, bSceneryArchive && !DatMesh, nullptr,
		DatMesh ? nullptr : ObjectTextures, nullptr, Placement.bBuilding ? &OutFrame.BuildingDetail : nullptr);
#if WITH_DEV_AUTOMATION_TESTS
	if (!DatMesh)
	{
		AuditDrawnMeshArchive(Cache.GetArchive().Get(), Placement.Model, 0, DrawCountBefore, OutFrame);
	}
#endif
}

uint32 RemoveOriginalViewEntityOwnedFixtures(TArray<AcOriginalView::FDraw>& Draws)
{
	TSet<uint32> EntityObjects;
	for (const AcOriginalView::FDraw& Draw : Draws)
	{
		if (Draw.EntityObjectId && Draw.TriangleCount)
		{
			EntityObjects.Add(Draw.EntityObjectId);
		}
	}
	return static_cast<uint32>(Draws.RemoveAll([&](const AcOriginalView::FDraw& Draw)
	{
		return Draw.FixtureObjectId && EntityObjects.Contains(Draw.FixtureObjectId);
	}));
}

static void AppendOriginalViewEntityMesh(AcOriginalView::FEntities& Entities, UAcRuntimeContentCacheDomain& WorldCache,
	const AcOriginalView::FEntityDraw& Draw, const UStaticMesh& Mesh, const FVector& Camera,
	AcOriginalView::FFrameTexturePins& TexturePins, AcOriginalView::FFrame& OutFrame,
	uint32& OutPending, uint32& OutMissing, const FOriginalViewRoomLighting* Room)
{
	using namespace AcOriginalView;
	TArray<FLocalLight, TInlineAllocator<MaxIndoorDeviceLights>> Nearby;
	const FOriginalViewRoomLighting Lighting = Room
		? SelectOriginalViewMeshLights(Mesh, Draw.Transform, Camera, *Room, Nearby) : FOriginalViewRoomLighting{};
#if WITH_DEV_AUTOMATION_TESTS
	const int32 DrawCountBefore = OutFrame.Draws.Num();
#endif
	AppendOriginalViewGeometry(Mesh, Draw.Transform, Camera, OutFrame, OutMissing,
		[&](int32 Slot, FAcRuntimeMaterialBindingData& Binding, UTexture2D*& Texture, FDraw& OutDraw)
		{
			if (!Entities.BindSurface(WorldCache, Draw, Slot, Binding, Texture, OutDraw.bClampTexture, OutPending))
			{
				return false;
			}
			if (Room && Draw.bActor && OutFrame.bActorFogValid)
			{
				OutDraw.Fog = (Binding.SurfaceType & OriginalViewAdditiveSurface) != 0
					? EFogSource::Disabled : EFogSource::Actor;
			}
			if (Texture)
			{
				TexturePins.Pin(*Texture);
			}
			return true;
		}, Room ? &Lighting : nullptr, nullptr, false, nullptr, nullptr, &Draw);
#if WITH_DEV_AUTOMATION_TESTS
	AuditDrawnMeshArchive(Entities.MeshCache().GetArchive().Get(), Draw.Mesh, Draw.Variant, DrawCountBefore, OutFrame);
#endif
}

void AppendOriginalViewEntities(AcOriginalView::FEntities& Entities, UAcRuntimeContentCacheDomain& WorldCache,
	uint32 RoomCell, const FVector& Camera,
	AcOriginalView::FFrameTexturePins& TexturePins, AcOriginalView::FFrame& OutFrame,
	TSet<const AcOriginalViewEntityPart*>& AdmittedParts, uint32& OutPending, uint32& OutMissing, uint32& OutDraws,
	AcOriginalView::FPicking& Picking, const FOriginalViewRoomLighting* Room, FObjectDrawReport* Report)
{
	using namespace AcOriginalView;
	const int32 FirstDraw = OutFrame.Draws.Num();
	FConvexVolume Frustum;
	GetViewFrustumBounds(Frustum, FMatrix(OutFrame.ViewProjection), true);
	for (const FEntityDraw& Draw : Entities.GetDraws())
	{
		const uint32 Cell = Draw.DrawCell;
		const bool bHasMemberships = !Draw.RegisteredRooms.IsEmpty();
		const bool bWholePart = Draw.UsesWholePartAdmission();
		const bool bInPoseCell = RoomCell ? Cell == RoomCell : (Cell & 0xffffu) < 0x100u;
		const bool bInCell = bHasMemberships ? Draw.RegisteredRooms.Contains(RoomCell) : bInPoseCell;
		if (!bInCell || (bWholePart && AdmittedParts.Contains(Draw.Part)))
		{
			continue;
		}
		const TCHAR** Outcome = Report ? Report->EntityOutcomes.Find(Draw.Part) : nullptr;
		const uint32 PendingBefore = OutPending;
		const UStaticMesh* Mesh = ResolveOriginalViewMesh(Entities.MeshCache(), Draw.Mesh, Draw.Variant,
			OutPending, OutMissing);
		if (!Mesh || !IsOriginalViewMeshVisible(*Mesh, Draw.Transform, Camera, Frustum))
		{
			if (Outcome && *Outcome)
			{
				*Outcome = Mesh ? TEXT("culled: view frustum") :
					(OutPending > PendingBefore ? TEXT("filtered: mesh pending") : TEXT("filtered: mesh unavailable"));
			}
			continue;
		}
		if (bWholePart && Room)
		{
			const FSphere Sphere = Entities.WorldDrawingSphere(Draw, *Mesh);
			if (!IntersectsPortalWindows(OutFrame, Room->Windows, FVector3f(Sphere.Center - Camera),
				static_cast<float>(Sphere.W)))
			{
				if (Outcome && *Outcome)
				{
					*Outcome = TEXT("culled: portal visibility");
				}
				continue;
			}
			// A rejected cone leaves the part eligible in a later registered room.
			AdmittedParts.Add(Draw.Part);
		}
		// Retail submits the built mesh to the full viewport after cone admission.
		const int32 PartFirstDraw = OutFrame.Draws.Num();
		// An exterior door can swing past its entrance aperture. Once the doorway
		// admits it, the whole leaf shares the scene depth test with the terrain.
		AppendOriginalViewEntityMesh(Entities, WorldCache, Draw, *Mesh, Camera, TexturePins, OutFrame,
			OutPending, OutMissing, Room);
		const uint32 Sections = static_cast<uint32>(OutFrame.Draws.Num() - PartFirstDraw);
		if (Outcome && *Outcome)
		{
			*Outcome = Sections ? nullptr : TEXT("filtered: no drawable mesh sections");
		}
		Picking.RecordAdmittedPart(Draw, Sections > 0);
		Entities.RecordDrawSections(Draw.Part->object_id, Sections);
	}
	OutDraws += static_cast<uint32>(OutFrame.Draws.Num() - FirstDraw);
}

FOriginalViewParticlePlacement MakeOriginalViewParticlePlacement(const FAcParticleDrawPolicy& Policy, uint32 BaseModel,
	FTransform Transform, const FVector& SortCenter, const FVector& EmitterOrigin, const FVector& Camera,
	const FAcParticleViewSettings& ViewSettings, float Scale, float Opacity)
{
	const FVector ViewCenter = AcUtil::ParticleViewerCenter(Transform, SortCenter, EmitterOrigin, Camera, ViewSettings);
	const int32 Level = AcUtil::ParticleDegradeLevel(Policy,
		FVector::Distance(Camera, ViewCenter) / AcUtil::AcToUe, Scale, ViewSettings);
	const uint32 Model = Level == INDEX_NONE ? BaseModel : Policy.DegradeLevels[Level].GfxId;
	if (!Model)
	{
		return {};
	}
	const EAcParticleFacingMode Facing = Level == INDEX_NONE ? Policy.FacingMode :
		static_cast<EAcParticleFacingMode>(Policy.DegradeLevels[Level].FacingMode);
	Transform.SetRotation(AcUtil::ParticleFacingRotation(Facing, Transform.GetRotation(), Camera - ViewCenter));
	return {BaseModel, Model == BaseModel ? 0u : Model, Transform, Opacity};
}

void SortOriginalViewCellParticles(TMap<uint32, TArray<FOriginalViewParticlePlacement>>& ByCell,
	const FVector& Camera, const FVector& Forward)
{
	for (TPair<uint32, TArray<FOriginalViewParticlePlacement>>& Cell : ByCell)
	{
		for (FOriginalViewParticlePlacement& Placement : Cell.Value)
		{
			Placement.ViewDepth = FVector::DotProduct(Forward, Placement.Transform.GetLocation() - Camera);
		}
		Algo::StableSort(Cell.Value, [](const FOriginalViewParticlePlacement& Left, const FOriginalViewParticlePlacement& Right)
		{
			return Left.ViewDepth > Right.ViewDepth;
		});
	}
}

static TMap<uint32, TArray<FOriginalViewParticlePlacement>> CollectOriginalViewStaticParticles(
	const UAcEffectsDomain& Effects, const UAcAssetLibrary& Assets, const FVector& Camera,
	TFunctionRef<bool(uint32)> IsVisibleCell)
{
	TMap<uint32, TArray<FOriginalViewParticlePlacement>> ByCell;
	const FAcParticleViewSettings& ViewSettings = Effects.GetParticleViewSettings();
	Effects.VisitOriginalViewStaticParticles(Camera, IsVisibleCell,
		[&](uint32 CellId, const FAcParticleCard& Card)
		{
			if (const FAcParticleDrawPolicy* Policy = Assets.FindParticleDrawPolicy(Card.GfxId))
			{
				FOriginalViewParticlePlacement Placement = MakeOriginalViewParticlePlacement(*Policy, Card.GfxId, Card.Transform,
					Policy->AcSortCenter, Card.EmitterOrigin, Camera, ViewSettings,
					static_cast<float>(Card.Transform.GetScale3D().Z), Card.Opacity);
				if (Placement.Model)
				{
					Placement.bStaticParticle = true;
					ByCell.FindOrAdd(CellId).Add(Placement);
				}
			}
		});
	return ByCell;
}

void CollectOriginalViewCensusParticles(const FAcNativeParticleState& Census,
	TFunctionRef<const FAcParticleDrawPolicy*(uint32)> FindPolicy, const FIntVector& WorldOrigin,
	const FAcParticleViewSettings& ViewSettings, const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
	TMap<uint32, TArray<FOriginalViewParticlePlacement>>& OutByCell, FObjectDrawReport* Report, bool bRooms)
{
	for (const TPair<uint32, FAcNativeParticleOwner>& Owner : Census.GetOwners())
	{
		if (!Owner.Value.bPresent)
		{
			continue;
		}
		for (const TPair<uint32, FAcNativeParticleEmitter>& Pair : Owner.Value.Emitters)
		{
			const FAcNativeParticleEmitter& Emitter = Pair.Value;
			const int32 ReportIndex = Report && Report->ObjectId == Owner.Key ? Report->AddEmitter() : INDEX_NONE;
			FParticleEmitterDrawReport* Entry = ReportIndex != INDEX_NONE ? &Report->Emitters[ReportIndex] : nullptr;
			if (Entry)
			{
				Entry->EmitterId = Pair.Key;
				Entry->InfoId = Emitter.Census.info_id;
				Entry->OccupiedSlots = Emitter.Census.occupied_count;
				Entry->bRooms = bRooms;
			}
			if (!(Emitter.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT))
			{
				if (Entry) { Entry->Reject(TEXT("culled: emitter cell unavailable"), Emitter.Census.occupied_count); }
				if (Emitter.ScriptId && Emitter.Census.occupied_count)
				{
					NoteDroppedScriptParticles(TEXT("emitter cell unavailable"), Owner.Key, Emitter.ScriptId,
						Emitter.Census.info_id, 0);
				}
				continue;
			}
			const FVector ChildOrigin = FAcNativeParticleState::ChildOrigin(Emitter.Range, WorldOrigin);
			if (!FAcNativeParticleState::IsEmitterInView(Emitter, Camera, ChildOrigin))
			{
				if (Entry)
				{
					const bool bBeyondDistance = FVector::Distance(Camera, ChildOrigin) >
						Emitter.Census.max_emit_distance_m * AcUtil::AcToUe;
					Entry->Reject(bBeyondDistance ? TEXT("culled: distance") : TEXT("culled: emitter ineligible"),
						Emitter.Census.occupied_count);
				}
				continue;
			}
			for (const AcParticleVisualState& State : Emitter.States)
			{
				if (!FAcNativeParticleState::IsDrawnRow(State))
				{
					if (Entry) { Entry->Reject(TEXT("filtered: hidden particle row")); }
					continue;
				}
				if (!IsVisibleCell(State.cell_id))
				{
					if (Entry) { Entry->Reject(TEXT("culled: cell visibility")); }
					continue;
				}
				const FAcParticleDrawPolicy* Policy = FindPolicy(State.base_gfx_id);
				if (!Policy)
				{
					if (Entry) { Entry->Reject(TEXT("filtered: missing particle policy")); }
					if (Emitter.ScriptId)
					{
						NoteDroppedScriptParticles(TEXT("missing particle policy"), Owner.Key, Emitter.ScriptId,
							Emitter.Census.info_id, State.base_gfx_id);
					}
					continue;
				}
				const FVector SortCenter(State.root_sort_center.x, State.root_sort_center.y, State.root_sort_center.z);
				FOriginalViewParticlePlacement Placement = MakeOriginalViewParticlePlacement(*Policy, State.base_gfx_id,
					FAcNativeParticleState::WorldTransform(State, WorldOrigin), SortCenter, ChildOrigin, Camera,
					ViewSettings, State.scale.z, State.material_alpha);
				if (Placement.Model)
				{
					if (Entry)
					{
						++Entry->AdmittedSlots;
					}
					Placement.ReportIndex = ReportIndex;
					Placement.OwnerId = Owner.Key;
					Placement.ScriptId = Emitter.ScriptId;
					Placement.InfoId = Emitter.Census.info_id;
					OutByCell.FindOrAdd(State.cell_id).Add(Placement);
				}
				else if (Entry)
				{
					Entry->Reject(TEXT("culled: model degrade policy"));
				}
			}
		}
	}
}

TMap<uint32, TArray<FOriginalViewParticlePlacement>> CollectOriginalViewCellParticles(
	const UAcEffectsDomain& Effects, const UAcAssetLibrary& Assets, const FAcFrameContextV2& Context,
	const FVector& Camera, const FVector& Forward, TFunctionRef<bool(uint32)> IsVisibleCell,
	FObjectDrawReport* Report, bool bRooms)
{
	TMap<uint32, TArray<FOriginalViewParticlePlacement>> ByCell =
		CollectOriginalViewStaticParticles(Effects, Assets, Camera, IsVisibleCell);
	const FAcNativeParticleState& Census = Effects.GetNativeParticles();
	if (Census.IsRetainedFrame(*Context.Frame, Context.BridgeEpoch))
	{
		CollectOriginalViewCensusParticles(Census,
			[&Assets](uint32 GfxId) { return Assets.FindParticleDrawPolicy(GfxId); }, Context.World->OriginLocation,
			Effects.GetParticleViewSettings(), Camera, IsVisibleCell, ByCell, Report, bRooms);
	}
	else
	{
		// Only a present owner's script-created emitter counts here; an animation hook's emitter has ScriptId 0.
		for (const TPair<uint32, FAcNativeParticleOwner>& Owner : Census.GetOwners())
		{
			if (!Owner.Value.bPresent)
			{
				continue;
			}
			const TPair<uint32, FAcNativeParticleEmitter>* Scripted = nullptr;
			for (const TPair<uint32, FAcNativeParticleEmitter>& Pair : Owner.Value.Emitters)
			{
				if (Pair.Value.ScriptId != 0)
				{
					Scripted = &Pair;
					break;
				}
			}
			if (Scripted)
			{
				NoteDroppedScriptParticles(TEXT("census frame not retained"), Owner.Key, Scripted->Value.ScriptId,
					Scripted->Value.Census.info_id, 0);
				break;
			}
		}
	}
	if (Context.Reader && Context.Reader->IsNative())
	{
		const FAcParticleViewSettings& ViewSettings = Effects.GetParticleViewSettings();
		Effects.VisitOriginalViewPlacedParticles(Context.PresentationFrame().SourceEpoch, Camera, IsVisibleCell,
			[&](uint32 CellId, const FAcParticleCard& Card)
			{
				if (const FAcParticleDrawPolicy* Policy = Assets.FindParticleDrawPolicy(Card.GfxId))
				{
					FOriginalViewParticlePlacement Placement = MakeOriginalViewParticlePlacement(*Policy, Card.GfxId,
						Card.Transform, Policy->AcSortCenter, Card.EmitterOrigin, Camera, ViewSettings,
						static_cast<float>(Card.Transform.GetScale3D().Z), Card.Opacity);
					if (Placement.Model)
					{
						ByCell.FindOrAdd(CellId).Add(Placement);
					}
				}
			});
	}
	SortOriginalViewCellParticles(ByCell, Camera, Forward);
	return ByCell;
}

uint32 AppendOriginalViewParticles(UAcRuntimeContentCacheDomain& Cache,
	TConstArrayView<FOriginalViewParticlePlacement> Particles, AcOriginalView::FPortalWindowRange Windows,
	const FVector& Camera, AcOriginalView::FFrame& Frame, AcOriginalView::FFrameTexturePins& OutTextures,
	uint32& OutPending, uint32& OutMissing, bool bSky,
	UAcRuntimeContentCacheDomain* ExtraTextures, FObjectDrawReport* Report)
{
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Cache.GetArchive();
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> ExtraArchive = ExtraTextures
		? ExtraTextures->GetArchive() : nullptr;
	uint32 StaticParticleDraws = 0;
	for (const FOriginalViewParticlePlacement& Particle : Particles)
	{
		FParticleEmitterDrawReport* Entry = Report && Particle.ReportIndex != INDEX_NONE
			? &Report->Emitters[Particle.ReportIndex] : nullptr;
		if (Entry)
		{
			++Entry->ProcessedSlots;
		}
		const uint32 PendingBefore = OutPending;
		const UStaticMesh* Mesh = ResolveOriginalViewMesh(Cache, Particle.Model, Particle.Variant, OutPending, OutMissing);
		if (!Mesh)
		{
			const bool bPending = OutPending > PendingBefore;
			if (Entry) { Entry->Reject(bPending ? TEXT("filtered: mesh pending") : TEXT("filtered: mesh unavailable")); }
			if (Particle.ScriptId && !bPending)
			{
				NoteDroppedScriptParticles(TEXT("mesh unavailable"), Particle.OwnerId, Particle.ScriptId,
					Particle.InfoId, Particle.Model);
			}
			continue;
		}
		const FParticleDraw Draw{Windows, Particle.Opacity, OutTextures, bSky, Particle.bStaticParticle, Entry};
		const int32 FirstDraw = Frame.Draws.Num();
		AppendOriginalViewGeometry(*Mesh, Particle.Transform, Camera, Frame, OutMissing,
			[&](int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, AcOriginalView::FDraw&)
			{
				if (!Cache.FindBoundStaticMeshSurface(Particle.Model, Slot, OutBinding, OutTexture, Particle.Variant))
				{
					return false;
				}
				// Matches the Original View texture variant in the particle mesh corpus.
				constexpr uint32 OriginalViewParticleTextureVariant = 1u << 28;
				const uint32 Source = OutBinding.TextureSourceId;
				const uint32 Variant = OutBinding.TextureVariant | OriginalViewParticleTextureVariant;
				UAcRuntimeContentCacheDomain* RetailTextures = nullptr;
				if (ExtraArchive && ExtraArchive->Contains(EAcRuntimeContentKind::Texture2D, Source, Variant))
				{
					RetailTextures = ExtraTextures;
				}
				else if (Archive && Archive->Contains(EAcRuntimeContentKind::Texture2D, Source, Variant))
				{
					RetailTextures = &Cache;
				}
				if (RetailTextures)
				{
					if (UTexture2D* RetailTexture = RetailTextures->FindRuntimeTexture(Source, Variant);
						RetailTexture && RetailTexture->GetResource())
					{
						OutTexture = RetailTexture;
					}
					else if (RetailTextures->RequestRuntimeTexture(Source, Variant, false) &&
						RetailTextures->IsRequestPending(Source, Variant))
					{
						++OutPending;
					}
				}
				return true;
			}, nullptr, nullptr, false, &Draw);
		if (Entry)
		{
			Entry->SubmittedSections += static_cast<uint32>(Frame.Draws.Num() - FirstDraw);
		}
		if (Particle.ScriptId && Frame.Draws.Num() == FirstDraw)
		{
			NoteDroppedScriptParticles(TEXT("no drawable section: surface, texture or blend"), Particle.OwnerId,
				Particle.ScriptId, Particle.InfoId, Particle.Model);
		}
#if WITH_DEV_AUTOMATION_TESTS
		AuditDrawnMeshArchive(Archive.Get(), Particle.Model, Particle.Variant, FirstDraw, Frame);
#endif
		if (Particle.bStaticParticle)
		{
			StaticParticleDraws += static_cast<uint32>(Frame.Draws.Num() - FirstDraw);
		}
	}
	return StaticParticleDraws;
}

void SortOriginalViewDraws(TArrayView<AcOriginalView::FDraw> Draws)
{
	Algo::StableSort(Draws, [](const AcOriginalView::FDraw& Left, const AcOriginalView::FDraw& Right)
	{
		return Left.DeferredQueue < Right.DeferredQueue;
	});
}

}

void AcOriginalView::AppendEntityPart(FEntities& Entities, UAcRuntimeContentCacheDomain& WorldCache,
	const FEntityDraw& Draw, const FVector& Camera, FFrameTexturePins& TexturePins, FFrame& OutFrame,
	uint32& OutPending, uint32& OutMissing)
{
	if (const UStaticMesh* Mesh = AcOriginalViewScenePrivate::ResolveOriginalViewMesh(Entities.MeshCache(), Draw.Mesh, Draw.Variant,
		OutPending, OutMissing))
	{
		AcOriginalViewScenePrivate::AppendOriginalViewEntityMesh(Entities, WorldCache, Draw, *Mesh, Camera, TexturePins, OutFrame,
			OutPending, OutMissing, nullptr);
	}
}
