#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiCommandPointer.h"

#include "Dom/JsonObject.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SVirtualWindow.h"

// A test's own window for pointer delivery (AcUiPointer::Inject): Slate content painted in an
// offscreen virtual window with its own hit grid, so a test routes real pointer events along the
// window's hit test with no platform window and no keyboard focus, and an ac_ui line run through the
// shared dispatcher. Shared by the pointer tests and the kit's list row tests.

namespace AcUiPointerTests
{
	/** An offscreen window over Content, painted with its own hit grid, that routes a test's events. */
	struct FUiPointerTestWindow
	{
		TSharedRef<SVirtualWindow> Window;
		TSharedRef<FHittestGrid> Grid = MakeShared<FHittestGrid>();
		FIntPoint Size;
		/** The paint's DPI scale (a UI Scale): Size is in pixels, so the layout is Size / Scale units. */
		float Scale = 1.0f;

		FUiPointerTestWindow(const TSharedRef<SWidget>& Content, const FIntPoint& InSize, float InScale = 1.0f)
			: Window(SNew(SVirtualWindow).Size(FVector2D(InSize)))
			, Size(InSize)
			, Scale(InScale)
		{
			Window->SetContent(Content);
		}

		/**
		 * Paint once, as a frame would: every widget gets geometry and its place in the hit grid. False, and nothing
		 * painted, with no renderer (a -nullrhi run makes no render target, and drawing into none crashes, #4739): a
		 * test that needs the paint checks FApp::CanEverRender first and skips.
		 */
		bool Paint() const
		{
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true);
			if (!Target)
			{
				return false;
			}
			FWidgetRenderer* Renderer = new FWidgetRenderer(true);
			Renderer->DrawWindow(Target, *Grid, Window, Scale, FVector2D(Size), 0.0f);
			FlushRenderingCommands();
			BeginCleanup(Renderer);
			return true;
		}

		FWidgetPath PathAt(const FVector2D& Point) const
		{
			TArray<FWidgetAndPointer> Bubble = Grid->GetBubblePath(Point, 0.0f, false);
			return FWidgetPath(Bubble);
		}

		AcUiPointer::FLocatePath Locate() const
		{
			return [this](const FVector2D& Point) { return PathAt(Point); };
		}
	};

	inline FVector2D UiPointerTestCentre(const SWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetTickSpaceGeometry();
		return FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5f));
	}

	/** One ac_ui console line through the shared dispatcher: its JSON, or null with OutError. */
	inline TSharedPtr<FJsonObject> ExecuteUiPointerTestLine(UWorld& World, const TCHAR* Line, FString& OutError)
	{
		TArray<FString> Tokens;
		FString(Line).ParseIntoArrayWS(Tokens);
		FJsonObject Params;
		AcUiCommand::FUiActionResult Result;
		if (!AcUiCommand::ParseConsoleArgs(Tokens, Params) || !AcUiCommand::Execute(World, Params, Result, OutError))
		{
			return nullptr;
		}
		return Result.Json;
	}

	/** A string field of an ac_ui result, or empty. */
	inline FString ReadUiPointerTestField(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		FString Value;
		return Json.IsValid() && Json->TryGetStringField(Field, Value) ? Value : FString();
	}

	/** Content at a fixed place in a small test window. */
	inline TSharedRef<SOverlay> MakeUiPointerTestContent(const TSharedRef<SWidget>& Content)
	{
		return SNew(SOverlay)
			+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(100.0f))
			[
				Content
			];
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
