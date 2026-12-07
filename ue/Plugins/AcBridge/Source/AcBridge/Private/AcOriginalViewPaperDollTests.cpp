#include "AcOriginalViewPaperDoll.h"

#include "AcOriginalViewRaster.h"
#include "AcOriginalViewScene.h"
#include "Algo/Count.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RenderResource.h"
#include "RHIGlobals.h"
#include "TextureResource.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewExamineFigureBindsTexturesTest,
	"Mattekar.UI.OriginalView.ExamineFigureBindsTextures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** One textured triangle in front of an identity camera. */
static AcOriginalView::FFrame MakeTexturedTriangle(const FTextureReference& Texture)
{
	AcOriginalView::FFrame Frame;
	Frame.Size = FIntPoint(8, 8);
	Frame.bCaptureCoverage = true;
	for (const FVector3f& Position : {FVector3f(-0.5f, -0.5f, 0.5f), FVector3f(0.5f, -0.5f, 0.5f), FVector3f(0.0f, 0.5f, 0.5f)})
	{
		AcOriginalView::FVertex& Vertex = Frame.Vertices.AddDefaulted_GetRef();
		Vertex.CameraRelativePosition = Position;
	}
	AcOriginalView::FDraw& Draw = Frame.Draws.AddDefaulted_GetRef();
	Draw.Texture = &Texture;
	Draw.TriangleCount = 1;
	return Frame;
}

bool FAcOriginalViewExamineFigureBindsTexturesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		AddInfo(TEXT("No renderer: the figure cannot be drawn."));
		return true;
	}
	// A reference no texture has bound samples the engine's default black texture, as a new texture's reference does
	// until the RHI thread repoints it (#6642: creature parts in the examination window drew black).
	FTextureReference Unbound;
	Unbound.BeginInit_GameThread();
	ON_SCOPE_EXIT
	{
		Unbound.BeginRelease_GameThread();
		FlushRenderingCommands();
	};
	UTexture2D* Bound = UTexture2D::CreateTransient(4, 4);
	if (!TestNotNull(TEXT("a texture was created"), Bound))
	{
		return false;
	}
	Bound->UpdateResource();
	// Flushing runs the RHI thread too, which binds the new texture's reference.
	FlushRenderingCommands();

	AcOriginalView::FPaperDoll Doll;
	TestFalse(TEXT("a doll that has drawn nothing has nothing to redraw"), Doll.DrewUnboundTextures());
	AcOriginalView::FFrameTexturePins NoPins;
	TestTrue(TEXT("the figure with an unbound texture is submitted"),
		Doll.Submit(MakeTexturedTriangle(Unbound), MoveTemp(NoPins)));
	FlushRenderingCommands();
	TestTrue(TEXT("a figure drawn before its texture was bound asks to be drawn again"), Doll.DrewUnboundTextures());

	AcOriginalView::FFrameTexturePins Pins;
	Pins.Pin(*Bound);
	TestTrue(TEXT("the figure with a bound texture is submitted"),
		Doll.Submit(MakeTexturedTriangle(Bound->TextureReference), MoveTemp(Pins)));
	FlushRenderingCommands();
	TestFalse(TEXT("a figure drawn with every texture bound is complete"), Doll.DrewUnboundTextures());

	AcOriginalView::FFrame Untextured = MakeTexturedTriangle(Unbound);
	Untextured.Draws[0].Texture = nullptr;
	AcOriginalView::FFrameTexturePins Empty;
	TestTrue(TEXT("an untextured figure is submitted"), Doll.Submit(MoveTemp(Untextured), MoveTemp(Empty)));
	FlushRenderingCommands();
	TestFalse(TEXT("an untextured draw has nothing to bind"), Doll.DrewUnboundTextures());

	// Reproduce the scene's deferred initialization running after the first figure draw.
	AcOriginalView::FPaperDoll FirstDoll;
	AcOriginalView::FFrame FirstFrame = MakeTexturedTriangle(Unbound);
	FirstFrame.Draws[0].Texture = nullptr;
	if (!TestTrue(TEXT("the first examine figure is submitted"), FirstDoll.Submit(MoveTemp(FirstFrame), {})))
	{
		return false;
	}
	FTextureRenderTargetResource* Resource = FirstDoll.GetTarget()->GameThread_GetRenderTargetResource();
	TArray<FColor> BeforeUpdate;
	if (!TestTrue(TEXT("the first figure can be read back"), Resource->ReadPixels(BeforeUpdate)))
	{
		return false;
	}
	const int32 CoveredPixels = Algo::CountIf(BeforeUpdate, [](const FColor& Pixel) { return Pixel.A > 0; });
	TestTrue(TEXT("the figure occupies only part of the viewport"), CoveredPixels > 0 && CoveredPixels < BeforeUpdate.Num());

	ENQUEUE_RENDER_COMMAND(AcExamineDeferredUpdate)(
		[Resource](FRHICommandListImmediate& Commands) { Resource->FlushDeferredResourceUpdate(Commands); });
	TArray<FColor> AfterUpdate;
	if (TestTrue(TEXT("the figure can be read back after deferred updates"), Resource->ReadPixels(AfterUpdate)))
	{
		TestTrue(TEXT("a deferred update preserves the first examine figure and its transparent background"),
			AfterUpdate == BeforeUpdate);
	}
	return true;
}

#endif
