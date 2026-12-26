#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "RHIResources.h"

class FRHICommandListImmediate;
class FTextureReference;

namespace AcOriginalView
{
	enum class EBlend : uint8
	{
		Opaque,
		Alpha,
		PremultipliedAlpha,
		InverseAlpha,
		Additive,
		AdditiveAlpha,
		AdditiveInverseAlpha,
		Detail,
		LandscapeDetail,
	};

	enum class ESkyLayer : uint8
	{
		None,
		Dome,
		Translucent,
		LitTranslucent,
		Particle,
	};

	struct FVertex
	{
		FVector3f CameraRelativePosition{FVector3f::ZeroVector};
		FVector3f Normal{FVector3f::UpVector};
		FVector2f TextureCoordinate{FVector2f::ZeroVector};
		FVector3f PrelitDiffuse{FVector3f::ZeroVector};
	};

	struct FPortalWindowRange
	{
		uint32 First = 0;
		uint32 Count = 0;
	};

	enum class EFogSource : uint8
	{
		Scene,
		Actor,
		Disabled,
	};

	enum class ETextureFiltering : uint8
	{
		Bilinear,
		Trilinear,
		Sharp,
		Anisotropic,
	};

	struct FDetailTexture
	{
		const FTextureReference* Texture = nullptr;
		float Tiling = 0.0f;
	};

	struct FDraw
	{
		const FTextureReference* Texture = nullptr;
		FVector3f Color{FVector3f::OneVector};
		float Opacity = 1.0f;
		float Diffuse = 1.0f;
		float Emissive = 0.0f;
		FVector2f TextureScale{1.0f, 1.0f};
		uint32 FirstVertex = 0;
		uint32 TriangleCount = 0;
		// Composition tags for entity geometry and whole-Setup fixture fallbacks.
		uint32 EntityObjectId = 0;
		uint32 FixtureObjectId = 0;
		EBlend Blend = EBlend::Opaque;
		ESkyLayer SkyLayer = ESkyLayer::None;
		EFogSource Fog = EFogSource::Scene;
		uint8 AlphaReference = 0;
		uint8 DeferredQueue = 0;
		FPortalWindowRange Windows;
		bool bWriteDepth = true;
		bool bCullClockwise = false;
		bool bTerrain = false;
		bool bTerrainWrap = false;
		bool bRecoverSourceAlpha = false;
		bool bPrelit = false;
		bool bBackdrop = false;
		bool bParticle = false;
		bool bClampTexture = false;
		bool bRetailClipmapSampling = false;
		bool bRetailObjectMipLimit = false;
		bool bEnvironmentTexture = false;
		bool bDistanceFieldText = false;
		/** Texture coordinates carry horizontal offsets from the player in highlight radii. */
		bool bTerrainHighlight = false;
	};

	struct FFrame
	{
		TArray<FVertex> Vertices;
		TArray<FDraw> Draws;
#if WITH_DEV_AUTOMATION_TESTS
		TArray<FString> UnexpectedAssets;
		TArray<FString> MeshArchives;
#endif
		TArray<FPortalWindowRange> PortalWindows;
		TArray<FVector4f> PortalEdges;
		FIntPoint Size{FIntPoint::ZeroValue};
		FMatrix44f ViewProjection{FMatrix44f::Identity};
		FVector3f LightDirection{FVector3f::ZeroVector};
		FVector3f LightColor{FVector3f::OneVector};
		FVector3f TerrainAmbient{FVector3f::ZeroVector};
		FVector3f ObjectAmbient{FVector3f::ZeroVector};
		FVector3f FogColor{FVector3f::ZeroVector};
		FVector3f ClearColor{FVector3f::ZeroVector};
		FVector2f FogRangeCentimeters{FVector2f::ZeroVector};
		/** The server's fog also covers the sky, which ordinary fog leaves clear. */
		bool bFogsSky = false;
		FVector3f ActorFogColor{FVector3f::ZeroVector};
		FVector2f ActorFogRangeCentimeters{FVector2f::ZeroVector};
		ETextureFiltering TextureFiltering = ETextureFiltering::Anisotropic;
		uint8 EnvironmentMipReduction = 0;
		FDetailTexture BuildingDetail;
		FDetailTexture EnvironmentDetail;
		FDetailTexture LandscapeDetail;
		bool bMultiPassAlpha = false;
		bool bActorFogValid = false;
		/** Clear to transparent and keep premultiplied coverage for a figure composited into the UI. */
		bool bCaptureCoverage = false;
		/**
		 * When set, the target starts as this texture's Size pixels from BackgroundOffset instead of ClearColor (an
		 * element drawn into a window's art, as retail's paper doll is); a texture of another pixel format, or one too
		 * small, clears as usual.
		 */
		const FTextureReference* Background = nullptr;
		FIntPoint BackgroundOffset{FIntPoint::ZeroValue};
	};

	/**
	 * Records Frame into Target and returns how many textured draws sampled a texture the RHI had not bound yet. A new
	 * texture's reference is repointed on the RHI thread, so until then it samples the engine's black default texture
	 * (#6642). A view drawn every frame heals on its own; one drawn once must draw again until this is 0.
	 */
	ACORIGINALVIEWRENDER_API uint32 Draw(FRHICommandListImmediate& Commands, FRHITexture* Target, const FFrame& Frame);
}
