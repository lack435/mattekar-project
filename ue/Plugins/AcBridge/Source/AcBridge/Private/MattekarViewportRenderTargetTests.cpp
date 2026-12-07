#include "MattekarViewportRenderTarget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	// Metadata-only RHI texture: exercises the real naming API without a GPU allocation.
	class FViewportTestTexture final : public FRHITexture
	{
	public:
		explicit FViewportTestTexture(ETextureCreateFlags Flags)
			: FRHITexture(FRHITextureCreateDesc::Create2D(TEXT("ViewportTest"))
				.SetExtent(16, 16).SetFormat(PF_B8G8R8A8).SetFlags(Flags)
				.SetInitialState(ERHIAccess::RTV))
		{
			// Reproduce Shipping even when automation runs in the editor.
			SetName(NAME_None);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarViewportRenderTargetNameTest,
	"Mattekar.Upscaler.ViewportRenderTargetName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarViewportRenderTargetNameTest::RunTest(const FString&)
{
	MattekarViewportRenderTarget::EnsureName(nullptr);
	TRefCountPtr<FViewportTestTexture> Backbuffer = new FViewportTestTexture(
		ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::Presentable);
	MattekarViewportRenderTarget::EnsureName(Backbuffer.GetReference());
	TestEqual(TEXT("Unnamed swapchain target gets the engine reference name"),
		Backbuffer->GetName(), FName(TEXT("BackbufferReference")));
	MattekarViewportRenderTarget::EnsureName(Backbuffer.GetReference());
	TestEqual(TEXT("Repeated draws preserve the name"), Backbuffer->GetName(), FName(TEXT("BackbufferReference")));

	TRefCountPtr<FViewportTestTexture> Buffered = new FViewportTestTexture(
		ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource);
	MattekarViewportRenderTarget::EnsureName(Buffered.GetReference());
	TestEqual(TEXT("Separate viewport target gets the engine buffered name"),
		Buffered->GetName(), FName(TEXT("BufferedRT")));

	Backbuffer->SetName(TEXT("UnexpectedNamedTarget"));
	MattekarViewportRenderTarget::EnsureName(Backbuffer.GetReference());
	TestEqual(TEXT("Existing names survive, including names Streamline may reject"),
		Backbuffer->GetName(), FName(TEXT("UnexpectedNamedTarget")));

	TRefCountPtr<FViewportTestTexture> Replacement = new FViewportTestTexture(
		ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::Presentable);
	MattekarViewportRenderTarget::EnsureName(Replacement.GetReference());
	TestEqual(TEXT("A replacement target is named independently"),
		Replacement->GetName(), FName(TEXT("BackbufferReference")));
	return true;
}

#endif
