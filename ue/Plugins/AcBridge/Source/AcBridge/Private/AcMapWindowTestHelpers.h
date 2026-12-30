#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcMapDomain.h"
#include "AcMapModel.h"
#include "AcMapSurface.h"
#include "AcMapWindow.h"
#include "AcTestScratch.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarMapSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

// The Map opened for a test, and its surface driven through the real pointer handlers: shared by the Map
// window tests and the region tests.

namespace AcMapWindowTests
{
	struct FOpenMap
	{
		FHudLayoutTestViewport Viewport;
		FString ScratchDir = FPaths::Combine(AcTestScratch::Dir(), TEXT("MapWindowTests"),
			FGuid::NewGuid().ToString());
		UMattekarMapSubsystem* Map = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcMapWindow* Window = nullptr;
		/** What the window copied last, kept off the clipboard of whoever runs the tests (#10279). */
		FString Copied;

		~FOpenMap()
		{
			if (Map != nullptr)
			{
				Map->CloseMap();
			}
			IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
		}

		bool Open(FAutomationTestBase& Test)
		{
			UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
			Map = NewObject<UMattekarMapSubsystem>(GameInstance);
			FAcUiModelTestAccess::PrepareMapSubsystem(*Map, ScratchDir);
			WindowManager = NewObject<UAcUiWindowManager>();
			UAcMapDomain* Domain = NewObject<UAcMapDomain>(GetTransientPackage());
			FAcUiModelTestAccess::SetMapDomainSubsystem(*Domain, *Map);
			Domain->RegisterWindowHooks(*WindowManager);
			return Reopen(Test);
		}

		/** A new window for the Map, presented and open, as OpenMap makes one. */
		bool Reopen(FAutomationTestBase& Test)
		{
			Window = CreateWidget<UAcMapWindow>(Viewport.World, UAcMapWindow::StaticClass());
			if (!Test.TestNotNull(TEXT("the map window is created"), Window))
			{
				return false;
			}
			Window->SetClipboardForTesting([this](const FString& Text) { Copied = Text; });
			Window->InitializeMap(Map);
			WindowManager->Present(Window);
			FAcUiModelTestAccess::AttachMapWindow(*Map, *Window);
			Window->SetMapPresentationVisible(true);
			return Test.TestTrue(TEXT("the native tree is built"), Window->HasRequiredMapBindings());
		}

		UAcMapModel& Model() const
		{
			return *Map->GetMapModel();
		}

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, Window->GetWindowFrame(), Name));
		}

		void Click(const TCHAR* Name) const
		{
			if (UButton* Button = Find<UButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		/** A marker at a fixed place, selected as a new one is. */
		FString AddMarker(const TCHAR* Name, const TCHAR* IconKey = TEXT("pin"), const TCHAR* ColorKey = TEXT("gold"),
			double EastWest = 12.5) const
		{
			FString Id;
			FString Diagnostic;
			Map->CreatePersonalMarkerAtCoordinates(EastWest, -34.5, Name, FString(), IconKey, ColorKey, Id, Diagnostic);
			return Id;
		}

		bool HasMarker(const FString& Id) const
		{
			FAcMapMarkerRecord Record;
			return Map->GetPersonalMarker(Id, Record);
		}

		/** The right click's menu (#4956). */
		UAcUiContextMenu* Menu() const
		{
			return Find<UAcUiContextMenu>(TEXT("MapMarkerMenu"));
		}

		/** The menu's entry carrying Key, or null. */
		const FAcUiMenuItem* MenuEntry(const TCHAR* Key) const
		{
			UAcUiContextMenu* MarkerMenu = Menu();
			return MarkerMenu ? MarkerMenu->GetItems().FindByPredicate(
				[Key](const FAcUiMenuItem& Item) { return Item.Payload.Key == FName(Key); }) : nullptr;
		}

		/** Choose the menu's entry carrying Key as a click on it does; false when the menu has none, or it is off. */
		bool ChooseMenuEntry(const TCHAR* Key) const
		{
			UAcUiContextMenu* MarkerMenu = Menu();
			const FAcUiMenuItem* Entry = MenuEntry(Key);
			if (!MarkerMenu || !Entry || !Entry->bEnabled)
			{
				return false;
			}
			UAcUiButton* Button = MarkerMenu->GetItemButton(static_cast<int32>(Entry - MarkerMenu->GetItems().GetData()));
			if (!Button)
			{
				return false;
			}
			Button->OnClicked.Broadcast();
			return true;
		}

		/** The Dereth map's right click on the marker Id, as the surface asks for it (the marker under the pointer). */
		void RightClickMarker(const FString& Id) const
		{
			FAcMapMarkerRecord Record;
			Map->GetPersonalMarker(Id, Record);
			FMattekarMapPoiFeature Under;
			Under.Id = Id;
			Under.Name = Record.Name;
			Under.Category = TEXT("personal_marker");
			Under.Count = 1;
			Under.Origin = EAcMapPoiOrigin::Personal;
			Under.Normalized = Record.Normalized;
			if (UAcMapSurface* Surface = Find<UAcMapSurface>(TEXT("MapSurface")))
			{
				Surface->RequestContextMenu(Record.EastWest, Record.NorthSouth, Under, FVector2D(200.0, 200.0));
			}
		}

		/** The Dereth map's right click on an empty spot at EastWest, NorthSouth. */
		void RightClickSpot(double EastWest, double NorthSouth) const
		{
			if (UAcMapSurface* Surface = Find<UAcMapSurface>(TEXT("MapSurface")))
			{
				Surface->RequestContextMenu(EastWest, NorthSouth, FMattekarMapPoiFeature(), FVector2D(200.0, 200.0));
			}
		}
	};

	/** A Map surface driven through its real Slate pointer handlers, laid out 640 x 480. */
	struct FSurfacePointer
	{
		/** The Dereth surface or the dungeon page (any widget with its own pointer handlers). */
		explicit FSurfacePointer(UWidget& Surface)
			: Widget(Surface.TakeWidget())
		{
		}

		TSharedRef<SWidget> Widget;
		FGeometry Geometry = FGeometry::MakeRoot(FVector2D(640.0, 480.0), FSlateLayoutTransform());

		FPointerEvent Event(const FVector2D& Local, const TSet<FKey>& Pressed, const FKey& Button,
			float WheelDelta = 0.0f) const
		{
			const FVector2D Screen = Geometry.LocalToAbsolute(Local);
			return FPointerEvent(0, Screen, Screen, Pressed, Button, WheelDelta, FModifierKeysState());
		}

		/** Press and release Button at Local without moving. */
		void Click(const FKey& Button, const FVector2D& Local) const
		{
			Widget->OnMouseButtonDown(Geometry, Event(Local, TSet<FKey>{Button}, Button));
			Widget->OnMouseButtonUp(Geometry, Event(Local, TSet<FKey>(), Button));
		}

		/** Press the left button at From, move to To, release there. */
		void Drag(const FVector2D& From, const FVector2D& To) const
		{
			const TSet<FKey> Left{EKeys::LeftMouseButton};
			Widget->OnMouseButtonDown(Geometry, Event(From, Left, EKeys::LeftMouseButton));
			Widget->OnMouseMove(Geometry, Event(To, Left, EKeys::LeftMouseButton));
			Widget->OnMouseButtonUp(Geometry, Event(To, TSet<FKey>(), EKeys::LeftMouseButton));
		}

		/** Move the pointer to Local with no button held. */
		void Move(const FVector2D& Local) const
		{
			Widget->OnMouseMove(Geometry, Event(Local, TSet<FKey>(), EKeys::Invalid));
		}

		/** One frame of the surface's view animation. */
		void Tick(float DeltaSeconds) const
		{
			Widget->Tick(Geometry, 0.0, DeltaSeconds);
		}

		/** Turn the wheel at Local: a positive Delta zooms in. */
		void Wheel(const FVector2D& Local, float Delta) const
		{
			Widget->OnMouseWheel(Geometry, Event(Local, TSet<FKey>(), EKeys::MouseWheelAxis, Delta));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
