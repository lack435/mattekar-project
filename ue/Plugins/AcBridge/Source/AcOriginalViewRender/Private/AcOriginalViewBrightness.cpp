#include "AcOriginalViewBrightness.h"

#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

class FAcOriginalViewBrightnessShader final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAcOriginalViewBrightnessShader);
	SHADER_USE_PARAMETER_STRUCT(FAcOriginalViewBrightnessShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Composite)
		SHADER_PARAMETER(FIntPoint, ViewportOrigin)
		SHADER_PARAMETER(float, Brightness)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FAcOriginalViewBrightnessShader,
	"/Plugin/AcOriginalView/Private/AcOriginalViewBrightness.usf", "MainPS", SF_Pixel);

void AcOriginalView::AddBrightnessPass(FRDGBuilder& Graph, FRDGTexture& Output,
	const FIntRect& Viewport, float Brightness)
{
	FIntRect Rect = Viewport;
	Rect.Clip(FIntRect(FIntPoint::ZeroValue, Output.Desc.Extent));
	if (Rect.IsEmpty())
	{
		return;
	}

	// Sample the encoded Slate composite. Copy just the game viewport and retain
	// the rest of the host window when writing the corrected pixels back.
	const FRDGTextureDesc CopyDesc = FRDGTextureDesc::Create2D(Rect.Size(), Output.Desc.Format,
		FClearValueBinding::None, TexCreate_ShaderResource);
	FRDGTextureRef Composite = Graph.CreateTexture(CopyDesc, TEXT("OriginalViewBrightnessSource"));
	FRHICopyTextureInfo Copy;
	Copy.SourcePosition = FIntVector(Rect.Min.X, Rect.Min.Y, 0);
	Copy.Size = FIntVector(Rect.Width(), Rect.Height(), 1);
	AddCopyTexturePass(Graph, &Output, Composite, Copy);

	FAcOriginalViewBrightnessShader::FParameters* Parameters = Graph.AllocParameters<FAcOriginalViewBrightnessShader::FParameters>();
	Parameters->Composite = Composite;
	Parameters->ViewportOrigin = Rect.Min;
	Parameters->Brightness = FMath::Clamp(Brightness, -0.2f, 1.0f);
	Parameters->RenderTargets[0] = FRenderTargetBinding(&Output, ERenderTargetLoadAction::ELoad);
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const TShaderMapRef<FAcOriginalViewBrightnessShader> Shader(ShaderMap);
	FPixelShaderUtils::AddFullscreenPass(Graph, ShaderMap, RDG_EVENT_NAME("OriginalViewBrightness"),
		Shader, Parameters, Rect);
}
