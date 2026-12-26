#include "AcOriginalViewRaster.h"

#include "CommonRenderResources.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "Math/Color.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "RHITextureReference.h"
#include "ShaderParameterStruct.h"

class FAcOriginalViewVertexShader final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAcOriginalViewVertexShader);
	SHADER_USE_PARAMETER_STRUCT(FAcOriginalViewVertexShader, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FOriginalVertex>, Vertices)
		SHADER_PARAMETER(FMatrix44f, ViewProjection)
		SHADER_PARAMETER(FVector3f, LightDirection)
		SHADER_PARAMETER(FVector3f, LightColor)
		SHADER_PARAMETER(FVector3f, Ambient)
		SHADER_PARAMETER(FVector2f, FogRangeCentimeters)
		SHADER_PARAMETER(float, MaterialDiffuse)
		SHADER_PARAMETER(float, MaterialEmissive)
		SHADER_PARAMETER(uint32, QuantizeDiffuse)
		SHADER_PARAMETER(uint32, UsePrelitDiffuse)
		SHADER_PARAMETER(uint32, DrawBackdrop)
		SHADER_PARAMETER(uint32, LandscapeDetail)
		SHADER_PARAMETER(uint32, FirstVertex)
	END_SHADER_PARAMETER_STRUCT()
};

class FAcOriginalViewPixelShader final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAcOriginalViewPixelShader);
	SHADER_USE_PARAMETER_STRUCT(FAcOriginalViewPixelShader, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(Texture2D, SurfaceTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, PortalWindows)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PortalEdges)
		SHADER_PARAMETER_SAMPLER(SamplerState, SurfaceSampler)
		SHADER_PARAMETER(FVector2f, InverseViewportSize)
		SHADER_PARAMETER(uint32, FirstPortalWindow)
		SHADER_PARAMETER(uint32, PortalWindowCount)
		SHADER_PARAMETER(FVector3f, FogColor)
		SHADER_PARAMETER(FVector3f, MaterialColor)
		SHADER_PARAMETER(float, MaterialOpacity)
		SHADER_PARAMETER(float, AlphaReference)
		SHADER_PARAMETER(float, TextureMipBias)
		SHADER_PARAMETER(FVector2f, TextureScale)
		SHADER_PARAMETER(uint32, RecoverSourceAlpha)
		SHADER_PARAMETER(uint32, QuantizeAlpha)
		SHADER_PARAMETER(uint32, CoverageOutput)
		SHADER_PARAMETER(uint32, DistanceFieldText)
		SHADER_PARAMETER(uint32, DistanceFieldTextFromRed)
		SHADER_PARAMETER(uint32, TerrainHighlight)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FAcOriginalViewVertexShader, "/Plugin/AcOriginalView/Private/AcOriginalView.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FAcOriginalViewPixelShader, "/Plugin/AcOriginalView/Private/AcOriginalView.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FAcOriginalViewPass, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FAcOriginalViewVertexShader::FParameters, Vertex)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, PortalWindows)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PortalEdges)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

template <ESamplerAddressMode Address>
static FRHISamplerState* OriginalViewSamplerForAddress(AcOriginalView::ETextureFiltering Filtering)
{
	using AcOriginalView::ETextureFiltering;
	switch (Filtering)
	{
	case ETextureFiltering::Bilinear:
		return TStaticSamplerState<SF_Bilinear, Address, Address, Address>::GetRHI();
	case ETextureFiltering::Trilinear:
	case ETextureFiltering::Sharp:
		return TStaticSamplerState<SF_Trilinear, Address, Address, Address>::GetRHI();
	case ETextureFiltering::Anisotropic:
		return TStaticSamplerState<SF_AnisotropicLinear, Address, Address, Address, 0, 16>::GetRHI();
	}
	checkNoEntry();
	return nullptr;
}

static FRHISamplerState* OriginalViewSampler(const AcOriginalView::FDraw& Draw,
	AcOriginalView::ETextureFiltering Filtering)
{
	using AcOriginalView::ESkyLayer;
	if (Draw.bDistanceFieldText)
	{
		return TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	}
	if (Draw.Blend == AcOriginalView::EBlend::LandscapeDetail)
	{
		return OriginalViewSamplerForAddress<AM_Wrap>(AcOriginalView::ETextureFiltering::Trilinear);
	}
	if (Draw.bClampTexture || Draw.SkyLayer == ESkyLayer::Dome ||
		(Draw.bTerrain && !Draw.bTerrainWrap))
	{
		return OriginalViewSamplerForAddress<AM_Clamp>(Filtering);
	}
	return OriginalViewSamplerForAddress<AM_Wrap>(Filtering);
}

namespace
{
	struct FOriginalViewSampleView
	{
		FRHITexture* Texture = nullptr;
		uint8 FirstMip = 0;
		uint8 MipCount = 0;

		bool operator==(const FOriginalViewSampleView& Other) const = default;

		friend uint32 GetTypeHash(const FOriginalViewSampleView& View)
		{
			return HashCombine(PointerHash(View.Texture), (View.FirstMip << 8) | View.MipCount);
		}
	};
}

static FOriginalViewSampleView OriginalViewTextureMips(FRHITexture& Texture,
	const AcOriginalView::FDraw& Draw, uint8 EnvironmentMipReduction)
{
	const FRHITextureDesc& Description = Texture.GetDesc();
	const uint8 AvailableMips = Description.NumMips;
	int32 FirstMip = 0;
	if (Draw.bEnvironmentTexture && EnvironmentMipReduction > 0)
	{
		constexpr int32 MinimumTextureLogSize = 3;
		const int32 SmallerSide = FMath::Min(Description.Extent.X, Description.Extent.Y);
		const int32 MaxReduction = FMath::Max(0,
			static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(SmallerSide))) - MinimumTextureLogSize);
		FirstMip = FMath::Min3<int32>(EnvironmentMipReduction, AvailableMips - 1, MaxReduction);
	}
	const uint8 RemainingMips = static_cast<uint8>(AvailableMips - FirstMip);
	const bool bLimitMips = Draw.bRetailClipmapSampling || Draw.bRetailObjectMipLimit;
	return {&Texture, static_cast<uint8>(FirstMip), bLimitMips ? FMath::Min<uint8>(4, RemainingMips) : RemainingMips};
}

/** The background's texture when it can seed a Size-pixel target in Target's format from Offset; null otherwise. */
static FRHITexture* FindOriginalViewBackground(const AcOriginalView::FFrame& Frame, const FRHITexture& Target)
{
	FRHITexture* Background = Frame.Background && Frame.Background->TextureReferenceRHI
		? Frame.Background->TextureReferenceRHI->GetReferencedTexture() : nullptr;
	if (!Background)
	{
		return nullptr;
	}
	const FRHITextureDesc& Description = Background->GetDesc();
	const FIntPoint End = Frame.BackgroundOffset + Frame.Size;
	const bool bFits = Frame.BackgroundOffset.X >= 0 && Frame.BackgroundOffset.Y >= 0 &&
		End.X <= Description.Extent.X && End.Y <= Description.Extent.Y && Frame.Size.X <= Target.GetDesc().Extent.X &&
		Frame.Size.Y <= Target.GetDesc().Extent.Y;
	return bFits && Description.Format == Target.GetDesc().Format ? Background : nullptr;
}

static FRHIBlendState* OriginalViewBlend(AcOriginalView::EBlend Blend, bool bCaptureCoverage)
{
	if (bCaptureCoverage)
	{
		switch (Blend)
		{
		case AcOriginalView::EBlend::Opaque:
			return TStaticBlendState<CW_RGBA>::GetRHI();
		case AcOriginalView::EBlend::Alpha:
		case AcOriginalView::EBlend::InverseAlpha:
			return TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
		case AcOriginalView::EBlend::PremultipliedAlpha:
			return TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
		default:
			// Additive surfaces contribute color without covering the underlying window.
			break;
		}
	}
	switch (Blend)
	{
	case AcOriginalView::EBlend::Alpha:
	case AcOriginalView::EBlend::LandscapeDetail:
		return TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
	case AcOriginalView::EBlend::PremultipliedAlpha:
		return TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
	case AcOriginalView::EBlend::InverseAlpha:
		return TStaticBlendState<CW_RGB, BO_Add, BF_InverseSourceAlpha, BF_SourceAlpha>::GetRHI();
	case AcOriginalView::EBlend::Additive:
		return TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_One>::GetRHI();
	case AcOriginalView::EBlend::AdditiveAlpha:
		return TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_One>::GetRHI();
	case AcOriginalView::EBlend::AdditiveInverseAlpha:
		return TStaticBlendState<CW_RGB, BO_Add, BF_InverseSourceAlpha, BF_One>::GetRHI();
	case AcOriginalView::EBlend::Detail:
		return TStaticBlendState<CW_RGB, BO_Add, BF_DestColor, BF_InverseSourceAlpha>::GetRHI();
	default:
		return TStaticBlendState<CW_RGB>::GetRHI();
	}
}

/** Textured draws whose reference the RHI thread has not repointed yet: they sample the default black texture. */
static uint32 CountUnboundOriginalViewTextures(const AcOriginalView::FFrame& Frame)
{
	const FRHITexture* Unbound = FRHITextureReference::GetDefaultTexture();
	uint32 Count = 0;
	for (const AcOriginalView::FDraw& Draw : Frame.Draws)
	{
		if (Draw.Texture && Draw.TriangleCount != 0 && (!Draw.Texture->TextureReferenceRHI ||
			Draw.Texture->TextureReferenceRHI->GetReferencedTexture() == Unbound))
		{
			++Count;
		}
	}
	return Count;
}

uint32 AcOriginalView::Draw(FRHICommandListImmediate& Commands, FRHITexture* Target,
	const AcOriginalView::FFrame& Frame)
{
	using namespace AcOriginalView;
	if (!Target)
	{
		return 0;
	}
	// Counted before the pass records: a reference only ever moves from unbound to bound, so the count never
	// understates what the pass samples.
	const uint32 UnboundTextures = CountUnboundOriginalViewTextures(Frame);
	FRDGBuilder Graph(Commands);
	const FRDGTextureRef Color = RegisterExternalTexture(Graph, Target, TEXT("OriginalViewColor"));
	const FRDGTextureRef Depth = Graph.CreateTexture(FRDGTextureDesc::Create2D(Frame.Size,
		PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_DepthStencilTargetable),
		TEXT("OriginalViewDepth"));
	if (FRHITexture* Background = FindOriginalViewBackground(Frame, *Target))
	{
		FRHICopyTextureInfo Copy;
		Copy.SourcePosition = FIntVector(Frame.BackgroundOffset.X, Frame.BackgroundOffset.Y, 0);
		Copy.Size = FIntVector(Frame.Size.X, Frame.Size.Y, 1);
		AddCopyTexturePass(Graph, RegisterExternalTexture(Graph, Background, TEXT("OriginalViewBackground")), Color, Copy);
	}
	else
	{
		AddClearRenderTargetPass(Graph, Color, Frame.bCaptureCoverage ? FLinearColor::Transparent
			: FLinearColor(Frame.ClearColor.X, Frame.ClearColor.Y, Frame.ClearColor.Z));
	}
	if (Frame.Vertices.IsEmpty())
	{
		Graph.Execute();
		return UnboundTextures;
	}
	static_assert(sizeof(FVertex) == 44);
	static_assert(sizeof(FPortalWindowRange) == 8);
	const FRDGBufferRef Vertices = CreateStructuredBuffer(Graph, TEXT("OriginalViewVertices"),
		sizeof(FVertex), Frame.Vertices.Num(), Frame.Vertices.GetData(),
		static_cast<uint64>(Frame.Vertices.Num()) * sizeof(FVertex), ERDGInitialDataFlags::NoCopy);
	const FPortalWindowRange EmptyWindow{};
	const FVector4f EmptyEdge(0.0f, 0.0f, 0.0f, 0.0f);
	const uint32 WindowCount = FMath::Max(Frame.PortalWindows.Num(), 1);
	const uint32 EdgeCount = FMath::Max(Frame.PortalEdges.Num(), 1);
	const FRDGBufferRef Windows = CreateStructuredBuffer(Graph, TEXT("OriginalViewPortalWindows"),
		sizeof(FPortalWindowRange), WindowCount, Frame.PortalWindows.IsEmpty() ? &EmptyWindow : Frame.PortalWindows.GetData(),
		WindowCount * sizeof(FPortalWindowRange), ERDGInitialDataFlags::NoCopy);
	const FRDGBufferRef Edges = CreateStructuredBuffer(Graph, TEXT("OriginalViewPortalEdges"),
		sizeof(FVector4f), EdgeCount, Frame.PortalEdges.IsEmpty() ? &EmptyEdge : Frame.PortalEdges.GetData(),
		EdgeCount * sizeof(FVector4f), ERDGInitialDataFlags::NoCopy);

	FAcOriginalViewPass* Pass = Graph.AllocParameters<FAcOriginalViewPass>();
	Pass->Vertex.Vertices = Graph.CreateSRV(Vertices);
	Pass->Vertex.ViewProjection = Frame.ViewProjection;
	Pass->Vertex.LightDirection = Frame.LightDirection;
	Pass->Vertex.LightColor = Frame.LightColor;
	Pass->Vertex.FogRangeCentimeters = Frame.FogRangeCentimeters;
	Pass->PortalWindows = Graph.CreateSRV(Windows);
	Pass->PortalEdges = Graph.CreateSRV(Edges);
	Pass->RenderTargets[0] = FRenderTargetBinding(Color, ERenderTargetLoadAction::ELoad);
	Pass->RenderTargets.DepthStencil = FDepthStencilBinding(Depth, ERenderTargetLoadAction::EClear,
		ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);
	const FGlobalShaderMap* Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const TShaderMapRef<FAcOriginalViewVertexShader> VertexShader(Map);
	const TShaderMapRef<FAcOriginalViewPixelShader> PixelShader(Map);
	Graph.AddPass(RDG_EVENT_NAME("OriginalViewWorld"), Pass, ERDGPassFlags::Raster,
		[Pass, &Frame, VertexShader, PixelShader](FRHICommandList& List)
		{
			FGraphicsPipelineStateInitializer Pipeline;
			List.ApplyCachedRenderTargets(Pipeline);
			List.SetViewport(0.0f, 0.0f, 0.0f, Frame.Size.X, Frame.Size.Y, 1.0f);
			Pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			Pipeline.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			Pipeline.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			Pipeline.PrimitiveType = PT_TriangleList;
			TMap<FOriginalViewSampleView, FShaderResourceViewRHIRef> SurfaceViews;
			for (const FDraw& Draw : Frame.Draws)
			{
				const bool bSky = Draw.SkyLayer != ESkyLayer::None;
			const bool bLitSky = Draw.SkyLayer == ESkyLayer::LitTranslucent;
			const bool bTranslucentSky = bLitSky || Draw.SkyLayer == ESkyLayer::Translucent;
				const bool bCullBackFaces = Draw.bCullClockwise || Draw.bParticle || bTranslucentSky;
				Pipeline.RasterizerState = bCullBackFaces ? TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI()
					: TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				if (bSky || Draw.bBackdrop)
				{
					Pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				}
				else if (Draw.Blend == EBlend::Detail || Draw.Blend == EBlend::LandscapeDetail)
				{
					Pipeline.DepthStencilState = TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI();
				}
				else
				{
					Pipeline.DepthStencilState = Draw.bWriteDepth ? TStaticDepthStencilState<true, CF_Greater>::GetRHI()
						: TStaticDepthStencilState<false, CF_Greater>::GetRHI();
				}
				Pipeline.BlendState = OriginalViewBlend(Draw.Blend, Frame.bCaptureCoverage);
				SetGraphicsPipelineState(List, Pipeline, 0);
				FAcOriginalViewVertexShader::FParameters Vertex = Pass->Vertex;
				Vertex.Ambient = Draw.bTerrain ? Frame.TerrainAmbient : Frame.ObjectAmbient;
			if (bSky && !bLitSky)
				{
					Vertex.Ambient = FVector3f::OneVector;
					Vertex.LightColor = FVector3f::ZeroVector;
				}
				if ((bSky && !Frame.bFogsSky) || Draw.Fog == EFogSource::Disabled)
				{
					Vertex.FogRangeCentimeters = FVector2f::ZeroVector;
				}
				else if (Draw.Fog == EFogSource::Actor)
				{
					Vertex.FogRangeCentimeters = Frame.ActorFogRangeCentimeters;
				}
				Vertex.MaterialDiffuse = Draw.Diffuse;
				Vertex.MaterialEmissive = Draw.Emissive;
				Vertex.QuantizeDiffuse = Draw.bTerrain ? 1u : 0u;
				Vertex.UsePrelitDiffuse = Draw.bPrelit ? 1u : 0u;
				Vertex.DrawBackdrop = Draw.bBackdrop ? 1u : 0u;
				Vertex.LandscapeDetail = Draw.Blend == EBlend::LandscapeDetail ? 1u : 0u;
				Vertex.FirstVertex = Draw.FirstVertex;
				SetShaderParameters(List, VertexShader, VertexShader.GetVertexShader(), Vertex);

				FRHITexture* Surface = Draw.Texture && Draw.Texture->TextureReferenceRHI
					? Draw.Texture->TextureReferenceRHI->GetReferencedTexture() : nullptr;
				// Both fallback textures would fill the glyph quad while its atlas is unavailable.
				if (Draw.bDistanceFieldText && (!Surface || Surface == FRHITextureReference::GetDefaultTexture()))
				{
					continue;
				}
				if (!Surface)
				{
					Surface = GWhiteTexture->TextureRHI.GetReference();
				}
				const FOriginalViewSampleView SampleView = OriginalViewTextureMips(*Surface, Draw, Frame.EnvironmentMipReduction);
				FShaderResourceViewRHIRef& View = SurfaceViews.FindOrAdd(SampleView);
				if (!View.IsValid())
				{
					FRHIViewDesc::FTextureSRV::FInitializer Description = FRHIViewDesc::CreateTextureSRV();
					Description.SetDimension(ETextureDimension::Texture2D).SetDisableSRGB(true);
					Description.SetMipRange(SampleView.FirstMip, SampleView.MipCount);
					View = List.CreateShaderResourceView(Surface, Description);
				}
				FAcOriginalViewPixelShader::FParameters Pixel;
				Pixel.SurfaceTexture = View.GetReference();
				Pixel.PortalWindows = Pass->PortalWindows;
				Pixel.PortalEdges = Pass->PortalEdges;
				Pixel.SurfaceSampler = OriginalViewSampler(Draw, Frame.TextureFiltering);
				Pixel.TextureMipBias = Frame.TextureFiltering == ETextureFiltering::Sharp &&
					Draw.Blend != EBlend::LandscapeDetail ? -1.4f : 0.0f;
				Pixel.TextureScale = Draw.TextureScale;
				Pixel.InverseViewportSize = FVector2f(1.0f / Frame.Size.X, 1.0f / Frame.Size.Y);
				Pixel.FirstPortalWindow = Draw.Windows.First;
				Pixel.PortalWindowCount = Draw.Windows.Count;
				Pixel.FogColor = Draw.Fog == EFogSource::Actor ? Frame.ActorFogColor : Frame.FogColor;
				Pixel.MaterialColor = Draw.Color;
				Pixel.MaterialOpacity = Draw.Opacity;
				Pixel.AlphaReference = static_cast<float>(Draw.AlphaReference);
				Pixel.RecoverSourceAlpha = Draw.bRecoverSourceAlpha ? 1u : 0u;
				Pixel.QuantizeAlpha = bTranslucentSky ? 1u : 0u;
				Pixel.CoverageOutput = !Frame.bCaptureCoverage ? 0u
					: Draw.Blend == EBlend::Opaque ? 1u : Draw.Blend == EBlend::InverseAlpha ? 2u : 0u;
				Pixel.DistanceFieldText = Draw.bDistanceFieldText ? 1u : 0u;
				Pixel.TerrainHighlight = Draw.bTerrainHighlight ? 1u : 0u;
				// The standard distance-field font atlas is G8. Its raw SRV puts coverage in red.
				Pixel.DistanceFieldTextFromRed = Draw.bDistanceFieldText && Surface->GetFormat() == PF_G8 ? 1u : 0u;
				SetShaderParameters(List, PixelShader, PixelShader.GetPixelShader(), Pixel);
				List.DrawPrimitive(0, Draw.TriangleCount, 1);
			}
		});
	Graph.SetTextureAccessFinal(Color, ERHIAccess::SRVMask);
	Graph.Execute();
	return UnboundTextures;
}
