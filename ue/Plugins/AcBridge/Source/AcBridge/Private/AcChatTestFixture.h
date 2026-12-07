#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/SAcUiTabButton.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

// ADR 0046 P3-27c: the chat drag and tab-group tests' shared fixture: a Chat domain on a painted
// 1920x1080 test viewport, its profile under a transient root, and a tab's gesture through its own
// Slate button, as the player's pointer delivers it.

namespace AcChatDragTests
{
	constexpr uint32 Gid = 0x50000027u;

	/** A Chat domain on a painted 1920x1080 test viewport, its profile under a transient root. */
	struct FDragFixture
	{
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ChatDrag"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcChatDomain* Domain = NewObject<UAcChatDomain>();
		UAcUiModel* Model = NewObject<UAcUiModel>();

		/** Open with a character file holding PanelsJson (the body of "panels"), or none. */
		explicit FDragFixture(const FString& PanelsJson = FString())
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000c8");
			Scope.bWritable = true;
			if (!PanelsJson.IsEmpty())
			{
				FFileHelper::SaveStringToFile(FString::Printf(
					TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{%s}}"), *PanelsJson),
					*FPaths::Combine(Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), FString::Printf(TEXT("%08X.json"), Gid)),
					FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}
			Manager->GetLayoutProfiles().SetRoot(Root);
			Manager->ActivateLayoutProfile(Scope, Gid);
			Domain->BindUiModel(Model);
			Domain->BindForTesting(Viewport.World, Manager);
			Domain->EnsureWindowsForTesting();
			Paint();
		}

		~FDragFixture()
		{
			UAcUiContextMenu::CloseOpenMenu();
			Domain->OnBridgeLost();
			Domain->BindUiModel(nullptr);
			Manager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		void Paint() const
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		/** Paint, tick Window (its deferred placement), and paint again. */
		void Settle(UAcChatWidget* Window) const
		{
			Paint();
			if (Window != nullptr)
			{
				Window->NativeTick(Window->GetCachedGeometry(), 0.0f);
			}
			Paint();
		}

		UAcChatWidget* Chat() const { return Domain->GetPrimaryWindow(); }

		/** The tab ids in list order. */
		TArray<FString> Order() const
		{
			TArray<FString> Ids;
			for (const FAcLayoutChatTab& Tab : Domain->GetTabs())
			{
				Ids.Add(Tab.Id);
			}
			return Ids;
		}

		static UAcUiTabStrip* Strip(const UAcChatWidget& Window)
		{
			return Cast<UAcUiTabStrip>(Window.WidgetTree->FindWidget(TEXT("ChatTabs")));
		}

		/** A point on Window's strip tab Index, Fraction of the way across it, half way down. */
		static FVector2D TabPoint(const UAcChatWidget& Window, int32 Index, double Fraction)
		{
			const UWidget* Tab = Strip(Window) != nullptr ? Strip(Window)->GetTabButton(Index) : nullptr;
			if (Tab == nullptr)
			{
				return FVector2D::ZeroVector;
			}
			const FGeometry& Geometry = Tab->GetCachedGeometry();
			return FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * FVector2D(Fraction, 0.5)));
		}

		static FPointerEvent Event(const FVector2D& At, bool bHeld)
		{
			TSet<FKey> Pressed;
			if (bHeld)
			{
				Pressed.Add(EKeys::LeftMouseButton);
			}
			return FPointerEvent(0, At, At, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		}
	};

	/** One tab's gesture through its own Slate button, as the player's pointer delivers it. */
	struct FTabGesture
	{
		TSharedPtr<SAcUiTabButton> Button;
		FGeometry Geometry;

		FTabGesture(const UAcChatWidget& Window, int32 Index)
		{
			const UAcUiTabStrip* Tabs = FDragFixture::Strip(Window);
			if (const UAcUiKitButton* Tab = Tabs != nullptr ? Cast<UAcUiKitButton>(Tabs->GetTabButton(Index)) : nullptr)
			{
				Button = Tab->GetTabSlateButton();
				Geometry = Tab->GetCachedGeometry();
			}
		}

		bool IsValid() const { return Button.IsValid(); }
		void Press(const FVector2D& At) const { Button->OnMouseButtonDown(Geometry, FDragFixture::Event(At, true)); }
		void Move(const FVector2D& At) const { Button->OnMouseMove(Geometry, FDragFixture::Event(At, true)); }
		void Release(const FVector2D& At) const
		{
			Button->OnMouseButtonUp(Geometry, FDragFixture::Event(At, false));
			Button->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
		}
		void LoseCapture() const { Button->OnMouseCaptureLost(FCaptureLostEvent(0, 0)); }
	};

	/** Where Window's first strip tab's top-left is (absolute). */
	inline FVector2D FirstTabOrigin(const UAcChatWidget& Window)
	{
		FVector2D Origin = FVector2D::ZeroVector;
		if (Window.GetStripTabIds().Num() > 0)
		{
			Window.GetTabScreenOrigin(Window.GetStripTabIds()[0], Origin);
		}
		return Origin;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
