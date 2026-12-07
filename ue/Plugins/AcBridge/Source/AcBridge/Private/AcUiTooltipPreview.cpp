#include "AcUiTooltipPreview.h"

#if !UE_BUILD_SHIPPING

#include "AcHudPanel.h"
#include "AcScreenshot.h"
#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "Widgets/IToolTip.h"

namespace
{
	/** Paint Widget once offscreen at Size and read the frame back (one colour per pixel, row major). */
	bool RenderUiTooltipPixels(const TSharedRef<SWidget>& Widget, const FIntPoint& Size, TArray<FColor>& OutPixels)
	{
		// Linear rendering into an sRGB target reads back the bytes the screen would show.
		FWidgetRenderer* Renderer = new FWidgetRenderer(false);
		UTextureRenderTarget2D* Target = Renderer->DrawWidget(Widget, FVector2D(Size));
		FlushRenderingCommands();
		bool bRead = false;
		if (Target != nullptr)
		{
			if (FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource())
			{
				bRead = Resource->ReadPixels(OutPixels) && OutPixels.Num() == Size.X * Size.Y;
			}
		}
		BeginCleanup(Renderer);
		return bRead;
	}

	/** Save the preview, opaque over black, as panels/tooltip/<Panel>_<Widget>.png; the path, or empty. */
	FString WriteUiTooltipPng(FName PanelId, const FString& WidgetName, const AcUiTooltipPreview::FPreview& Preview)
	{
		if (Preview.Pixels.Num() != Preview.SizePx.X * Preview.SizePx.Y || Preview.Pixels.IsEmpty())
		{
			return FString();
		}
		const FString Dir = FPaths::ConvertRelativePathToFull(GetDefault<UEngine>()->GameScreenshotSaveDirectory.Path)
			/ TEXT("panels") / TEXT("tooltip");
		// A qualified name's '/' becomes '_': the stem is a bare file name.
		const FString File = Dir / (AcScreenshot::SanitizeFileStem(PanelId.ToString() + TEXT("_") + WidgetName) +
			TEXT(".png"));
		TArray<FColor> Opaque = Preview.Pixels;
		for (FColor& Pixel : Opaque)
		{
			Pixel.A = 255;
		}
		const FImageView View(Opaque.GetData(), Preview.SizePx.X, Preview.SizePx.Y);
		return IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true) && FImageUtils::SaveImageByExtension(*File, View)
			? File : FString();
	}
}

const TCHAR* AcUiTooltipPreview::Render(const UWidget& Widget, FPreview& OutPreview, bool bFullDetail)
{
	OutPreview = FPreview();
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		return TEXT("no_renderer");
	}
	TSharedPtr<SWidget> Tooltip;
	FVector2D Size = FVector2D::ZeroVector;
	// The shared surface first: Apply clears the widget's own Slate tooltip when it registers.
	if (UAcTooltipWidget* Shared = UAcTooltipWidget::CreatePreview(Widget, bFullDetail))
	{
		OutPreview.Source = TEXT("shared");
		OutPreview.Text = UAcTooltipWidget::GetText(&Widget, bFullDetail).ToString();
		// The widget holds its Slate tree only weakly: keep it before measuring.
		Tooltip = Shared->TakeWidget();
		Size = Shared->MeasurePreview();
	}
	else
	{
		const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
		const TSharedPtr<IToolTip> SlateToolTip = Slate.IsValid() ? Slate->GetToolTip() : nullptr;
		if (!SlateToolTip.IsValid() || SlateToolTip->IsEmpty())
		{
			return TEXT("no_tooltip");
		}
		OutPreview.Source = TEXT("slate");
		Tooltip = SlateToolTip->AsWidget();
		Tooltip->SlatePrepass(1.0f);
		Size = FVector2D(Tooltip->GetDesiredSize());
	}
	OutPreview.SizePx = FIntPoint(FMath::CeilToInt(Size.X), FMath::CeilToInt(Size.Y));
	if (!Tooltip.IsValid() || OutPreview.SizePx.X <= 0 || OutPreview.SizePx.Y <= 0)
	{
		return TEXT("no_tooltip");
	}
	RenderUiTooltipPixels(Tooltip.ToSharedRef(), OutPreview.SizePx, OutPreview.Pixels);
	// The paint laid the tooltip out, so its text is walked where it was drawn.
	AcUiTextCheck::CollectSlateRuns(*Tooltip, FVector2D::ZeroVector, OutPreview.Runs, OutPreview.bTruncated);
	if (OutPreview.Text.IsEmpty())
	{
		TArray<FString> Lines;
		for (const FAcUiTextRun& Run : OutPreview.Runs)
		{
			Lines.Add(Run.Text);
		}
		OutPreview.Text = FString::Join(Lines, TEXT("\n"));
	}
	return nullptr;
}

bool AcUiTooltipPreview::Execute(UWorld& World, FName PanelId, const FJsonObject& Params,
	AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	FString WidgetName;
	if (!Params.TryGetStringField(TEXT("widget"), WidgetName) || WidgetName.IsEmpty())
	{
		OutError = TEXT("tooltip needs widget: the name of a widget in the panel's own tree");
		return false;
	}
	bool bFullDetail = false;
	if (const TSharedPtr<FJsonValue> FullDetail = Params.Values.FindRef(TEXT("full_detail")))
	{
		// Strict, as every ac_ui bool: a string would read "yes" as true.
		if (FullDetail->Type != EJson::Boolean)
		{
			OutError = TEXT("tooltip full_detail must be a bool");
			return false;
		}
		bFullDetail = FullDetail->AsBool();
	}
	// #2238: a viewport in layout units to fit a rich tooltip to instead of the real one ("1536x864").
	TOptional<FVector2D> Viewport;
	FString ViewportText;
	if (Params.TryGetStringField(TEXT("viewport"), ViewportText))
	{
		FString Width;
		FString Height;
		const bool bSplit = ViewportText.Split(TEXT("x"), &Width, &Height, ESearchCase::IgnoreCase);
		const int32 Columns = bSplit && Width.IsNumeric() ? FCString::Atoi(*Width) : 0;
		const int32 Rows = bSplit && Height.IsNumeric() ? FCString::Atoi(*Height) : 0;
		if (Columns < 320 || Rows < 240 || Columns > 8192 || Rows > 8192)
		{
			OutError = TEXT("tooltip viewport must be \"WxH\" layout units, each 240-8192 (320 wide at least)");
			return false;
		}
		Viewport = FVector2D(Columns, Rows);
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), TEXT("tooltip"));
	Json->SetStringField(TEXT("widget"), WidgetName);
	Json->SetBoolField(TEXT("full_detail"), bFullDetail);
	OutResult.Json = Json;
	// A shell's widgets have tooltips too (Settings), and a read presses nothing.
	UUserWidget* Surface = AcUiPanels::FindLiveSurface(World, PanelId);
	const UAcHudPanel* Panel = Cast<UAcHudPanel>(Surface);
	const UWidget* Frame = Panel != nullptr ? Panel->GetWindowFrame() : nullptr;
	const UWidget* Widget = Surface != nullptr && Surface->WidgetTree != nullptr
		? AcUiKitChrome::Resolve(*Surface->WidgetTree, Frame, WidgetName) : nullptr;
	FPreview Preview;
	const TOptional<FVector2D> PriorViewport = UAcTooltipWidget::GetViewportOverride();
	if (Viewport.IsSet())
	{
		UAcTooltipWidget::SetViewportOverride(Viewport);
	}
	const TCHAR* Refusal = Surface == nullptr ? TEXT("panel_missing")
		: Widget == nullptr ? TEXT("widget_missing") : Render(*Widget, Preview, bFullDetail);
	// The screen it was fitted to: the override's, else the real one.
	const FVector2D Screen = Widget != nullptr ? UAcTooltipWidget::GetTooltipViewport(*Widget) : FVector2D::ZeroVector;
	const bool bFits = Widget != nullptr && UAcTooltipWidget::FitsOnScreen(*Widget, FVector2D(Preview.SizePx));
	UAcTooltipWidget::SetViewportOverride(PriorViewport);
	if (Refusal != nullptr)
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), Refusal);
		return true;
	}
	Json->SetStringField(TEXT("result"), TEXT("rendered"));
	Json->SetStringField(TEXT("source"), Preview.Source);
	Json->SetStringField(TEXT("text"), Preview.Text);
	TArray<TSharedPtr<FJsonValue>> SizePx;
	SizePx.Add(MakeShared<FJsonValueNumber>(Preview.SizePx.X));
	SizePx.Add(MakeShared<FJsonValueNumber>(Preview.SizePx.Y));
	Json->SetArrayField(TEXT("size_px"), SizePx);
	TArray<TSharedPtr<FJsonValue>> ViewportUnits;
	ViewportUnits.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Screen.X)));
	ViewportUnits.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Screen.Y)));
	Json->SetArrayField(TEXT("viewport_units"), ViewportUnits);
	Json->SetBoolField(TEXT("fits"), bFits);
	TArray<TSharedPtr<FJsonValue>> Runs;
	for (const FAcUiTextRun& Run : Preview.Runs)
	{
		Runs.Add(MakeShared<FJsonValueObject>(AcUiTextCheck::RunToJson(Run)));
	}
	Json->SetArrayField(TEXT("runs"), Runs);
	Json->SetBoolField(TEXT("truncated"), Preview.bTruncated);
	const FString File = WriteUiTooltipPng(PanelId, WidgetName, Preview);
	if (File.IsEmpty())
	{
		Json->SetField(TEXT("file"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Json->SetStringField(TEXT("file"), File);
	}
	return true;
}

#endif // !UE_BUILD_SHIPPING
