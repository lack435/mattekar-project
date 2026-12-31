#include "AcNotificationsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcNotificationsWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiContextMenu.h"
#include "Layout/SlateRect.h"

void UAcNotificationsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	if (UiModel != nullptr)
	{
		UiModel->OnSystemMessage.AddUniqueDynamic(this, &UAcNotificationsDomain::HandleSystemMessage);
	}
}

void UAcNotificationsDomain::Deinitialize()
{
	if (UiModel != nullptr)
	{
		UiModel->OnSystemMessage.RemoveDynamic(this, &UAcNotificationsDomain::HandleSystemMessage);
	}
	UiModel = nullptr;
	TeardownWidget();
	Stack.Clear();
	ClearRetailNotices();
	Subsystem = nullptr;
}

void UAcNotificationsDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld)
	{
		Stack.ClearWorldLines();
		ClearRetailNotices();
	}
	else
	{
		RetailStack.Tick(Dt);
		PresentRetailNotices();
	}
	Stack.Tick(Dt);
	if (!Ctx.bInWorld && Stack.IsEmpty())
	{
		TeardownWidget();
		return;
	}
	if (Stack.IsEmpty() && Widget == nullptr)
	{
		return;
	}
	EnsureWidget();
	if (Widget != nullptr)
	{
		// Outside the world the character list or the lobby fills the screen.
		const int32 ZOrder = Ctx.bInWorld ? AcUiZBands::GameMessages : AcUiZBands::NotificationsOverShells;
		Widget->ConfigureHudViewportZOrders(ZOrder, ZOrder);
		Widget->ShowLines(Stack.GetLines());
		TArray<FBox2D> Behind;
		if (const UAcUiWindowManager* Manager = Ctx.bInWorld && !Stack.IsEmpty()
			? Subsystem->GetDomain<UAcUiWindowManager>() : nullptr)
		{
			TArray<FBox2D> Windows;
			UAcNotificationsWidget::GatherWindows(Manager->GetStack(), Windows);
			Manager->GatherOtherHudFrames(*Widget, Behind);
			Behind.Append(Windows);
			FSlateRect Menu;
			if (const UAcUiContextMenu* Open = UAcUiContextMenu::GetOpenMenu(); Open && Open->GetOpenRect(Menu))
			{
				Behind.Add(Widget->ToLayoutUnits(Menu));
			}
		}
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(Widget);
		Widget->PlateOver(Behind,
			Scale > 0.0f ? UWidgetLayoutLibrary::GetViewportSize(Widget) / Scale : FVector2D::ZeroVector);
	}
}

void UAcNotificationsDomain::OnBridgeLost()
{
	Stack.ClearWorldLines();
	ClearRetailNotices();
	TeardownWidget();
}

void UAcNotificationsDomain::Post(const FText& Text, EAcNotificationSeverity Severity, bool bShowOutsideWorld)
{
	FAcNotificationLine Line;
	Line.Text = Text;
	Line.Source = EAcNotificationSource::Mattekar;
	Line.Severity = Severity;
	Line.bShowOutsideWorld = bShowOutsideWorld;
	Stack.Push(MoveTemp(Line));
	Posted.Broadcast(Text);
}

void UAcNotificationsDomain::ShowChatRefusal(const FString& Text)
{
	FAcNotificationLine Line;
	Line.Text = FText::FromString(Text);
	Line.Severity = EAcNotificationSeverity::Warning;
	Stack.PushChatRefusal(MoveTemp(Line));
}

bool UAcNotificationsDomain::ShapeGameLine(const FAcUiSystemMessage& Message, bool bInventoryOpen, FText& OutText)
{
	// The game's own words, unchanged (F6b Q2). A later filter or reword goes here.
	OutText = FText::FromString(Message.Text);
	return !Message.Text.IsEmpty() && !(Message.bGiftRefusal && bInventoryOpen);
}

void UAcNotificationsDomain::AddGameLine(const FAcUiSystemMessage& Message)
{
	if (!Message.bScreen || Message.Text.IsEmpty())
	{
		return;
	}
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	FAcNotificationLine Line;
	const bool bShown = ShapeGameLine(Message, Inventory && Inventory->IsInventoryVisible(), Line.Text);
	Line.Source = EAcNotificationSource::Game;
	Line.ChatType = Message.ChatType;
	if (Message.ChatType == 0x1A)
	{
		RetailStack.Push(Line);
	}
	if (bShown)
	{
		Stack.Push(MoveTemp(Line));
	}
}

void UAcNotificationsDomain::HandleSystemMessage(const FAcUiSystemMessage& Message)
{
	AddGameLine(Message);
}

void UAcNotificationsDomain::PresentRetailNotices()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (!Host)
	{
		return;
	}
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	if (!Legacy || !Legacy->IsRetailUiHosted() || RetailStack.IsEmpty())
	{
		Host->SetScreenNotices(nullptr);
		return;
	}
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy->GetNativeUiPreviewAppearance();
	if (!RetailWindow || RetailWindowAppearance.Pin() != Appearance)
	{
		Host->SetScreenNotices(nullptr);
		RetailWindowAppearance = Appearance;
		RetailWindow = Appearance->CreateRetailWindow(0x21000011, 0x10000048);
	}
	if (RetailWindow)
	{
		// The viewport's gmSpewBoxUI, re/wire/ui-screen-notices.md.
		TArray<FAcRetailListRow> Rows;
		for (const FAcNotificationLine& Line : RetailStack.GetLines())
		{
			FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
			Row.TemplateKey = 0x1000004A;
			Row.Fields.Add({0x1000004A, Line.Text.ToString(), 0xFFFFFF00u, {}});
		}
		RetailWindow->SetLayoutList(0x10000049, 0x21000011, Rows, INDEX_NONE);
		Host->SetScreenNotices(&RetailWindow->GetBrush());
	}
}

void UAcNotificationsDomain::ClearRetailNotices()
{
	RetailStack.Clear();
	if (UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr)
	{
		Host->SetScreenNotices(nullptr);
	}
	RetailWindow.Reset();
	RetailWindowAppearance.Reset();
}

void UAcNotificationsDomain::EnsureWidget()
{
	if (Widget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	Widget = CreateWidget<UAcNotificationsWidget>(World, UAcNotificationsWidget::StaticClass());
	if (Widget != nullptr)
	{
		Widget->ShowLines(Stack.GetLines());
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcNotificationsDomain::TeardownWidget()
{
	if (Widget != nullptr)
	{
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
}

// Live checks and captures: a Mattekar line on the centre-screen stack (the lines expire in seconds).
static FAutoConsoleCommandWithWorldAndArgs GNotificationsPostCmd(
	TEXT("ac.Notifications.Post"),
	TEXT("Live check: show a line centre-screen. Args: <text...>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcNotificationsDomain* Domain = Bridge != nullptr ? Bridge->GetDomain<UAcNotificationsDomain>() : nullptr;
		if (Domain != nullptr && !Args.IsEmpty())
		{
			Domain->Post(FText::FromString(FString::Join(Args, TEXT(" "))));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GNotificationsPostWarningCmd(
	TEXT("ac.Notifications.PostWarning"),
	TEXT("Live check: show a warning line centre-screen. Args: <text...>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcNotificationsDomain* Domain = Bridge != nullptr ? Bridge->GetDomain<UAcNotificationsDomain>() : nullptr;
		if (Domain != nullptr && !Args.IsEmpty())
		{
			Domain->Post(FText::FromString(FString::Join(Args, TEXT(" "))), EAcNotificationSeverity::Warning);
		}
	}));
