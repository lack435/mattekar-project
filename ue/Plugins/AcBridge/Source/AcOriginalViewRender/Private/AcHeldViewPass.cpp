#include "AcHeldViewPass.h"

#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

class FAcHeldViewShader final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAcHeldViewShader);
	SHADER_USE_PARAMETER_STRUCT(FAcHeldViewShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Held)
		SHADER_PARAMETER_SAMPLER(SamplerState, HeldSampler)
		SHADER_PARAMETER(FVector2f, ViewportOrigin)
		SHADER_PARAMETER(FVector2f, ViewportSize)
		SHADER_PARAMETER(float, Opacity)
		SHADER_PARAMETER(float, Warp)
		SHADER_PARAMETER(FVector4f, Motion)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FAcHeldViewShader, "/Plugin/AcOriginalView/Private/AcHeldView.usf", "MainPS", SF_Pixel);

void AcOriginalView::AddHeldViewPass(FRDGBuilder& Graph, FRDGTexture& Output, const FIntRect& Viewport,
	FRDGTexture& Held, float Opacity, float Warp, const FLinearColor& Motion)
{
	FAcHeldViewShader::FParameters* Parameters = Graph.AllocParameters<FAcHeldViewShader::FParameters>();
	Parameters->Held = &Held;
	Parameters->HeldSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->ViewportOrigin = FVector2f(Viewport.Min);
	Parameters->ViewportSize = FVector2f(Viewport.Size());
	Parameters->Opacity = Opacity;
	Parameters->Warp = FMath::Clamp(Warp, 0.0f, 1.0f);
	Parameters->Motion = FVector4f(Motion);
	Parameters->RenderTargets[0] = FRenderTargetBinding(&Output, ERenderTargetLoadAction::ELoad);
	const FGlobalShaderMap* Shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const TShaderMapRef<FAcHeldViewShader> Shader(Shaders);
	FPixelShaderUtils::AddFullscreenPass(Graph, Shaders, RDG_EVENT_NAME("AcHeldView"), Shader, Parameters, Viewport,
		TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI());
}
