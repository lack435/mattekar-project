#if WITH_EDITOR

#include "AcRetailUiCrawlDiagnostics.h"

#include "AcCore/AcUiPanel.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcChatRetailSurface.h"
#include "AcInventoryRetailSurface.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPresentationFrameDomain.h"
#include "AcRadarRetailSurface.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcVitalsHud.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Layout/Geometry.h"
#include "Layout/SlateRect.h"
#include "Math/Vector2D.h"
#include "CoreGlobals.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceNull.h"
#include "Serialization/JsonReader.h"
#endif

static TWeakObjectPtr<UWorld> CrawlWorld;
static double CrawlDeadline = 0.0;
static TMap<TPair<TWeakObjectPtr<const UAcRetailWindowSurface>, const IAcOriginalViewRetailWindow*>, int32> CrawlPaintCounts;
static TArray<TSharedPtr<FJsonValue>> CrawlPaints;
static bool bCrawlTruncated = false;
static constexpr int32 CrawlPaintsPerSurface = 6;
static constexpr int32 CrawlMaximumSurfaces = 256;

static TArray<TSharedPtr<FJsonValue>> CrawlRect(const AcCore::FUiRect& Rect)
{
	return {MakeShared<FJsonValueNumber>(Rect.Left), MakeShared<FJsonValueNumber>(Rect.Top),
		MakeShared<FJsonValueNumber>(Rect.Right), MakeShared<FJsonValueNumber>(Rect.Bottom)};
}

static FSlateRect CrawlScreenRect(const FGeometry& Geometry, const FGeometry& Viewport, float ViewportScale)
{
	const FVector2D Position = Viewport.AbsoluteToLocal(Geometry.LocalToAbsolute(FVector2D::ZeroVector)) * ViewportScale;
	const FVector2D End = Viewport.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize())) * ViewportScale;
	return FSlateRect(Position.X, Position.Y, End.X, End.Y);
}

// The viewport geometry is a tick (desktop-space) geometry. A paint geometry is in its window's space, which in a
// floating PIE window lacks the window's desktop offset (#6539); Slate's own desktop geometry adds it the same way.
static FGeometry CrawlDesktopGeometry(const FGeometry& Paint, const FVector2D& WindowToDesktop)
{
	FGeometry Desktop = Paint;
	Desktop.AppendTransform(FSlateLayoutTransform(WindowToDesktop));
	return Desktop;
}

TSharedPtr<FJsonObject> FAcRetailUiCrawl::Inspect(const UWidget& Surface, const IAcOriginalViewRetailWindow* Window,
	const FGeometry& Geometry)
{
	AcCore::FUiPanelInspection Panel;
	const bool bReady = Window && Window->InspectPanel(Panel);
	const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("surface"), Surface.GetPathName());
	Result->SetBoolField(TEXT("panel_ready"), bReady);
	const FGeometry Viewport = UWidgetLayoutLibrary::GetViewportWidgetGeometry(&Surface);
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(&Surface);
	const FSlateRect Screen = CrawlScreenRect(Geometry, Viewport, Scale);
	Result->SetArrayField(TEXT("screen"), {MakeShared<FJsonValueNumber>(Screen.Left), MakeShared<FJsonValueNumber>(Screen.Top),
		MakeShared<FJsonValueNumber>(Screen.Right - Screen.Left), MakeShared<FJsonValueNumber>(Screen.Bottom - Screen.Top)});
	bool bShown = true;
	for (const UWidget* Widget = &Surface; Widget; Widget = Widget->GetParent())
	{
		bShown &= Widget->IsVisible();
	}
	Result->SetBoolField(TEXT("shown"), bShown);
	TArray<TSharedPtr<FJsonValue>> Elements;
	for (const AcCore::FUiElementInspection& Element : Panel.Elements)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("parent"), Element.Parent == static_cast<size_t>(-1) ? -1.0 : static_cast<double>(Element.Parent));
		Row->SetNumberField(TEXT("key"), Element.Key);
		Row->SetNumberField(TEXT("id"), Element.Id);
		Row->SetNumberField(TEXT("type"), Element.Type);
		Row->SetNumberField(TEXT("state"), Element.State);
		Row->SetNumberField(TEXT("image"), Element.Image);
		Row->SetNumberField(TEXT("draw_mode"), Element.DrawMode);
		if (Element.Label)
		{
			Row->SetStringField(TEXT("label"), UTF16_TO_TCHAR(Element.Label->c_str()));
		}
		else
		{
			Row->SetField(TEXT("label"), MakeShared<FJsonValueNull>());
		}
		Row->SetBoolField(TEXT("label_truncated"), Element.bLabelTruncated);
		if (Element.Checked)
		{
			Row->SetBoolField(TEXT("checked"), *Element.Checked);
		}
		else
		{
			Row->SetField(TEXT("checked"), MakeShared<FJsonValueNull>());
		}
		Row->SetBoolField(TEXT("button"), Element.bButton);
		Row->SetBoolField(TEXT("ghosted"), Element.bGhosted);
		Row->SetBoolField(TEXT("visible"), Element.bVisible);
		Row->SetBoolField(TEXT("shown"), Element.bShown);
		Row->SetBoolField(TEXT("image_override"), Element.bImageOverride);
		Row->SetArrayField(TEXT("box"), CrawlRect(Element.Box));
		Row->SetArrayField(TEXT("clip"), CrawlRect(Element.Clip));
		Elements.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("elements"), Elements);
	return Result;
}

bool FAcRetailUiCrawl::FindFigureContent(const TArray<FColor>& Pixels, int32 Width, int32 Height, int32 (&OutBox)[4],
	int32& OutCount)
{
	OutBox[0] = Width;
	OutBox[1] = Height;
	OutBox[2] = 0;
	OutBox[3] = 0;
	OutCount = 0;
	if (Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height)
	{
		return false;
	}
	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			// The figure is premultiplied over a transparent clear: anything it drew has alpha.
			if (Pixels[Y * Width + X].A != 0)
			{
				OutBox[0] = FMath::Min(OutBox[0], X);
				OutBox[1] = FMath::Min(OutBox[1], Y);
				OutBox[2] = FMath::Max(OutBox[2], X + 1);
				OutBox[3] = FMath::Max(OutBox[3], Y + 1);
				++OutCount;
			}
		}
	}
	return OutCount > 0;
}

void FAcRetailUiCrawl::AddViewportFigure(FJsonObject& Result, const UAcRetailWindowSurface& Surface)
{
	UTextureRenderTarget2D* Figure = Surface.ViewportFigure.Get();
	if (!Figure)
	{
		return;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	const FIntRect& Rect = Surface.ViewportFigureRect;
	Json->SetArrayField(TEXT("viewport"), {MakeShared<FJsonValueNumber>(Rect.Min.X), MakeShared<FJsonValueNumber>(Rect.Min.Y),
		MakeShared<FJsonValueNumber>(Rect.Max.X), MakeShared<FJsonValueNumber>(Rect.Max.Y)});
	Json->SetArrayField(TEXT("size"), {MakeShared<FJsonValueNumber>(Figure->SizeX), MakeShared<FJsonValueNumber>(Figure->SizeY)});
	TArray<FColor> Pixels;
	FTextureRenderTargetResource* Resource = Figure->GameThread_GetRenderTargetResource();
	int32 Box[4] = {};
	int32 Count = 0;
	if (!Resource || !Resource->ReadPixels(Pixels))
	{
		Json->SetStringField(TEXT("content"), TEXT("unread"));
	}
	else if (FindFigureContent(Pixels, Figure->SizeX, Figure->SizeY, Box, Count))
	{
		Json->SetArrayField(TEXT("content"), {MakeShared<FJsonValueNumber>(Box[0]), MakeShared<FJsonValueNumber>(Box[1]),
			MakeShared<FJsonValueNumber>(Box[2]), MakeShared<FJsonValueNumber>(Box[3])});
	}
	else
	{
		Json->SetField(TEXT("content"), MakeShared<FJsonValueNull>());
	}
	Json->SetNumberField(TEXT("covered"), Count);
	Result.SetObjectField(TEXT("figure"), Json);
}

void FAcRetailUiCrawl::RecordPaint(const UAcRetailWindowSurface& Surface, const FGeometry& Geometry,
	const FVector2D& WindowToDesktop)
{
	if (CrawlDeadline == 0.0 || FPlatformTime::Seconds() > CrawlDeadline || Surface.GetWorld() != CrawlWorld.Get())
	{
		return;
	}
	const TPair<TWeakObjectPtr<const UAcRetailWindowSurface>, const IAcOriginalViewRetailWindow*> Key(&Surface, Surface.Window.Get());
	if (!CrawlPaintCounts.Contains(Key) && CrawlPaintCounts.Num() >= CrawlMaximumSurfaces)
	{
		bCrawlTruncated = true;
		return;
	}
	int32& Count = CrawlPaintCounts.FindOrAdd(Key);
	if (Count >= CrawlPaintsPerSurface)
	{
		return;
	}
	if (const TSharedPtr<FJsonObject> Row = Inspect(Surface, Surface.Window.Get(), CrawlDesktopGeometry(Geometry, WindowToDesktop)))
	{
		Row->SetNumberField(TEXT("paint"), Count++);
		Row->SetNumberField(TEXT("frame"), static_cast<double>(GFrameCounter));
		CrawlPaints.Add(MakeShared<FJsonValueObject>(Row));
	}
}

void FAcRetailUiCrawl::Execute(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	if (!World || Arguments.IsEmpty())
	{
		Output.Log(TEXT("Usage: ac.OriginalView.UiCrawl arm|snapshot|dump|cancel [output.json]"));
		return;
	}
	if (Arguments[0] == TEXT("arm") || Arguments[0] == TEXT("cancel"))
	{
		CrawlPaints.Reset();
		CrawlPaintCounts.Reset();
		bCrawlTruncated = false;
		CrawlWorld = World;
		CrawlDeadline = Arguments[0] == TEXT("arm") ? FPlatformTime::Seconds() + 10.0 : 0.0;
		Output.Logf(TEXT("AC_UI_CRAWL %s"), *Arguments[0]);
		return;
	}
	const bool bDump = Arguments[0] == TEXT("dump");
	if (!bDump && Arguments[0] != TEXT("snapshot"))
	{
		Output.Log(TEXT("AC_UI_CRAWL unknown action"));
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Surfaces;
	for (TObjectIterator<UAcRetailWindowSurface> It; It; ++It)
	{
		if (It->GetWorld() == World)
		{
			if (const TSharedPtr<FJsonObject> Row = Inspect(**It, It->Window.Get(), It->GetCachedGeometry()))
			{
				AddViewportFigure(*Row, **It);
				Surfaces.Add(MakeShared<FJsonValueObject>(Row));
			}
		}
	}
	// The Inventory draws its own retail window rather than through a window surface.
	for (TObjectIterator<UAcInventoryRetailSurface> It; It; ++It)
	{
		if (It->GetWorld() == World)
		{
			if (const TSharedPtr<FJsonObject> Row = Inspect(**It, It->Window.Get(), It->GetCachedGeometry()))
			{
				Surfaces.Add(MakeShared<FJsonValueObject>(Row));
			}
		}
	}
	for (TObjectIterator<UAcChatRetailSurface> It; It; ++It)
	{
		// Hidden floating windows retain a visible surface and its last geometry for reuse.
		const UAcRetailUiDomain* Host = It->Owner ? It->Owner->RetailHostedOn.Get() : nullptr;
		if (It->GetWorld() == World && Host && Host->IsHosted(**It))
		{
			Surfaces.Add(MakeShared<FJsonValueObject>(Inspect(**It, It->Window.Get(), It->GetCachedGeometry())));
		}
	}
	for (TObjectIterator<UAcRadarRetailSurface> It; It; ++It)
	{
		if (It->GetWorld() == World)
		{
			Surfaces.Add(MakeShared<FJsonValueObject>(Inspect(**It, It->Window.Get(), It->GetCachedGeometry())));
		}
	}
	for (TObjectIterator<UAcVitalsWidget> It; It; ++It)
	{
		const UImage* Image = It->RetailImage.Get();
		const UAcRetailUiDomain* Host = It->RetailHostedOn.Get();
		if (It->GetWorld() == World && Host && Image && Host->IsHosted(*Image))
		{
			Surfaces.Add(MakeShared<FJsonValueObject>(Inspect(*Image, It->RetailWindow.Get(), Image->GetCachedGeometry())));
		}
	}
	for (TObjectIterator<UAcRetailDialogSurface> It; It; ++It)
	{
		// A dismissed dialog retains its window for reuse, but is no longer on the host.
		if (It->GetWorld() == World && It->IsShowingDialog())
		{
			Surfaces.Add(MakeShared<FJsonValueObject>(Inspect(**It, It->Window.Get(), It->GetCachedGeometry())));
		}
	}
	const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	const UAcBridgeSubsystem* Subsystem = World->GetSubsystem<UAcBridgeSubsystem>();
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const UAcPresentationFrameDomain* Frames = Subsystem ? Subsystem->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Frames ? Frames->GetPresentationFrame() : nullptr;
	Result->SetStringField(TEXT("backend"), Reader ? (Reader->IsNative() ? TEXT("native") : TEXT("retail")) : TEXT("unavailable"));
	Result->SetBoolField(TEXT("in_world"), Frame && Frame->bInWorld);
	Result->SetNumberField(TEXT("player"), Frame ? Frame->PlayerGuid : 0);
	Result->SetArrayField(TEXT("surfaces"), Surfaces);
	Result->SetArrayField(TEXT("paints"), bDump && CrawlWorld.Get() == World ? CrawlPaints : TArray<TSharedPtr<FJsonValue>>{});
	Result->SetBoolField(TEXT("truncated"), bDump && bCrawlTruncated);
	FString Json;
	FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Json));
	const FString Path = Arguments.Num() > 1 ? FPaths::ConvertRelativePathToFull(Arguments[1])
		: FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("UiCrawl/latest.json"));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	const bool bSaved = FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	Output.Logf(TEXT("AC_UI_CRAWL %s %s"), bSaved ? TEXT("saved") : TEXT("failed"), *Path);
	if (bDump)
	{
		CrawlDeadline = 0.0;
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice RetailUiCrawlCommand(
	TEXT("ac.OriginalView.UiCrawl"), TEXT("Read hosted retail control state and record the first six paints for a UI crawl."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&FAcRetailUiCrawl::Execute));

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	class FAcCrawlTestWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		explicit FAcCrawlTestWindow(uint32 InRoot) : Root(InRoot) {}
		void SetMeterValue(uint32, float) override {}
		void SetText(uint32, const FString&) override {}
		void SetState(uint32, uint32) override {}
		void SetVisible(uint32, bool) override {}
		const FSlateBrush& GetBrush() override { return Brush; }
		bool InspectPanel(AcCore::FUiPanelInspection& OutInspection) const override
		{
			AcCore::FUiElementInspection Element{};
			Element.Id = Root;
			Element.bShown = true;
			OutInspection.Elements = {Element};
			return true;
		}
	private:
		uint32 Root = 0;
		FSlateBrush Brush;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiCrawlCustomSurfacesTest,
	"Mattekar.UI.OriginalView.UiCrawl.CustomSurfaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiCrawlCustomSurfacesTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UAcChatRetailSurface* Chat = NewObject<UAcChatRetailSurface>(World);
	UAcChatRetailSurface* DetachedChat = NewObject<UAcChatRetailSurface>(World);
	UAcChatWidget* ChatOwner = NewObject<UAcChatWidget>(World);
	UAcRetailUiDomain* Host = NewObject<UAcRetailUiDomain>(World);
	UAcRadarRetailSurface* Radar = NewObject<UAcRadarRetailSurface>(World);
	UAcVitalsWidget* Vitals = NewObject<UAcVitalsWidget>(World);
	UAcRetailDialogSurface* Dialog = NewObject<UAcRetailDialogSurface>(World);
	UAcRetailDialogSurface* Dismissed = NewObject<UAcRetailDialogSurface>(World);
	Chat->Window = MakeShared<FAcCrawlTestWindow>(0x10000600u);
	Chat->Owner = ChatOwner;
	DetachedChat->Window = Chat->Window;
	DetachedChat->Owner = ChatOwner;
	ChatOwner->RetailHostedOn = Host;
	Host->HostWindow(AcRetailUiWindow::MainChat, *Chat);
	Host->HostWindow(AcRetailUiWindow::FloatingChat[0], *DetachedChat);
	Host->ReleaseWindow(*DetachedChat);
	DetachedChat->SetVisibility(ESlateVisibility::Visible);
	Radar->Window = MakeShared<FAcCrawlTestWindow>(0x100006D1u);
	Vitals->RetailImage = NewObject<UImage>(World);
	Vitals->RetailWindow = MakeShared<FAcCrawlTestWindow>(0x100005F9u);
	Vitals->RetailHostedOn = Host;
	Host->HostWindow(Vitals->GetRetailElementId(), *Vitals->RetailImage, Vitals->RetailWindow);
	Dialog->Window = MakeShared<FAcCrawlTestWindow>(0x15u);
	Dismissed->Window = Dialog->Window;
	Dialog->HostedOn = NewObject<UAcRetailUiDomain>(World);
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("ui-crawl-"), TEXT(".json"));
	FOutputDeviceNull Output;
	FAcRetailUiCrawl::Execute({TEXT("snapshot"), Path}, World, Output);
	FString Text;
	TSharedPtr<FJsonObject> Snapshot;
	const bool bParsed = FFileHelper::LoadFileToString(Text, *Path)
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Snapshot);
	TestTrue(TEXT("The command wrote a snapshot"), bParsed);
	if (bParsed)
	{
		TMap<FString, uint32> Roots;
		for (const TSharedPtr<FJsonValue>& Value : Snapshot->GetArrayField(TEXT("surfaces")))
		{
			const TSharedPtr<FJsonObject> Surface = Value->AsObject();
			if (Surface->GetBoolField(TEXT("panel_ready")))
			{
				Roots.Add(Surface->GetStringField(TEXT("surface")), static_cast<uint32>(
					Surface->GetArrayField(TEXT("elements"))[0]->AsObject()->GetNumberField(TEXT("id"))));
			}
		}
		TestEqual(TEXT("Chat's window is inspected"), Roots.FindRef(Chat->GetPathName()), 0x10000600u);
		TestFalse(TEXT("A detached but visible floating Chat is excluded"), Roots.Contains(DetachedChat->GetPathName()));
		TestEqual(TEXT("Radar's window is inspected"), Roots.FindRef(Radar->GetPathName()), 0x100006D1u);
		TestEqual(TEXT("The hosted Vitals image is inspected"), Roots.FindRef(Vitals->RetailImage->GetPathName()), 0x100005F9u);
		TestEqual(TEXT("The active confirmation is inspected"), Roots.FindRef(Dialog->GetPathName()), 0x15u);
		TestFalse(TEXT("A dismissed confirmation is excluded"), Roots.Contains(Dismissed->GetPathName()));
	}
	IFileManager::Get().Delete(*Path);
	Host->ReleaseWindow(*Chat);
	Host->ReleaseWindow(*Vitals->RetailImage);
	Vitals->RetailHostedOn = nullptr;
	ChatOwner->RetailHostedOn = nullptr;
	Dialog->HostedOn = nullptr;
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiCrawlTransformedBoundsTest,
	"Mattekar.UI.OriginalView.UiCrawl.TransformedBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiCrawlTransformedBoundsTest::RunTest(const FString&)
{
	// Desktop offset and viewport scale must cancel before viewport DPI is applied.
	const FGeometry Viewport = FGeometry::MakeRoot(FVector2D(1280.0, 720.0),
		FSlateLayoutTransform(1.5f, FVector2D(200.0, 100.0)));
	const FGeometry Host = Viewport.MakeChild(FVector2D(800.0, 600.0),
		FSlateLayoutTransform(1.505f, FVector2D(239.0, 0.0)));
	const FGeometry Surface = Host.MakeChild(FVector2D(800.0, 600.0), FSlateLayoutTransform());
	for (const float Scale : {1.0f, 0.75f})
	{
		const FSlateRect Screen = CrawlScreenRect(Surface, Viewport, Scale);
		TestTrue(TEXT("translated origin is in viewport pixels"), FMath::IsNearlyEqual(Screen.Left, 239.0f * Scale, 0.001f));
		TestTrue(TEXT("desktop offset is removed"), FMath::IsNearlyZero(Screen.Top, 0.001f));
		TestTrue(TEXT("width includes the host scale"), FMath::IsNearlyEqual(Screen.Right - Screen.Left, 1204.0f * Scale, 0.001f));
		TestTrue(TEXT("height includes the host scale"), FMath::IsNearlyEqual(Screen.Bottom - Screen.Top, 903.0f * Scale, 0.001f));
		// The crawler interpolates this window-pixel control center within screen.
		const FVector2D Control(620.0, 350.0);
		const FVector2D Point(Screen.Left + Control.X / 800.0 * (Screen.Right - Screen.Left),
			Screen.Top + Control.Y / 600.0 * (Screen.Bottom - Screen.Top));
		const FVector2D Local = Surface.AbsoluteToLocal(Viewport.LocalToAbsolute(Point / Scale));
		TestTrue(TEXT("the control center maps back through the full geometry"), Local.Equals(Control, 0.001));
	}
	const FGeometry Unscaled = Viewport.MakeChild(FVector2D(300.0, 100.0),
		FSlateLayoutTransform(FVector2D(714.0, 668.0)));
	const FSlateRect Screen = CrawlScreenRect(Unscaled, Viewport, 1.0f);
	TestEqual(TEXT("ordinary toolbar geometry is unchanged"), Screen, FSlateRect(714.0f, 668.0f, 1014.0f, 768.0f));

	// A floating PIE window at a desktop offset paints in window space; its tick geometry is in desktop space (#6539).
	for (const FVector2D WindowOffset : {FVector2D(65.0, 65.0), FVector2D(410.0, 230.0)})
	{
		const FGeometry DesktopViewport = FGeometry::MakeRoot(FVector2D(1024.0, 768.0), FSlateLayoutTransform(WindowOffset));
		const FGeometry Tick = DesktopViewport.MakeChild(FVector2D(120.0, 54.0), FSlateLayoutTransform(FVector2D(337.0, 658.0)));
		const FGeometry WindowRoot = FGeometry::MakeRoot(FVector2D(1024.0, 768.0), FSlateLayoutTransform());
		const FGeometry Paint = WindowRoot.MakeChild(FVector2D(120.0, 54.0), FSlateLayoutTransform(FVector2D(337.0, 658.0)));
		const FSlateRect Settled = CrawlScreenRect(Tick, DesktopViewport, 1.0f);
		TestEqual(TEXT("the settled snapshot is in viewport pixels"), Settled, FSlateRect(337.0f, 658.0f, 457.0f, 712.0f));
		TestEqual(TEXT("a paint sample matches the settled snapshot"),
			CrawlScreenRect(CrawlDesktopGeometry(Paint, WindowOffset), DesktopViewport, 1.0f), Settled);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiCrawlFigureContentTest,
	"Mattekar.UI.OriginalView.UiCrawl.FigureContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiCrawlFigureContentTest::RunTest(const FString&)
{
	TArray<FColor> Pixels;
	Pixels.Init(FColor(0, 0, 0, 0), 8 * 6);
	int32 Box[4] = {};
	int32 Count = 0;
	TestFalse(TEXT("a clear figure drew nothing"), FAcRetailUiCrawl::FindFigureContent(Pixels, 8, 6, Box, Count));
	TestEqual(TEXT("nothing counted"), Count, 0);
	Pixels[1 * 8 + 2] = FColor(10, 20, 30, 255);
	Pixels[4 * 8 + 6] = FColor(0, 0, 0, 1);
	TestTrue(TEXT("drawn pixels are found"), FAcRetailUiCrawl::FindFigureContent(Pixels, 8, 6, Box, Count));
	TestEqual(TEXT("left"), Box[0], 2);
	TestEqual(TEXT("top"), Box[1], 1);
	TestEqual(TEXT("right is exclusive"), Box[2], 7);
	TestEqual(TEXT("bottom is exclusive"), Box[3], 5);
	TestEqual(TEXT("two pixels"), Count, 2);
	TestFalse(TEXT("a short read is refused"), FAcRetailUiCrawl::FindFigureContent(Pixels, 8, 7, Box, Count));
	return true;
}

#endif

#endif
