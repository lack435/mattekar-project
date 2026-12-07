#include "AcCursorDomain.h"

#include "AcBridgeReader.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcFrameContext.h"
#include "AcHudPanel.h"
#include "AcLegacyViewDomain.h"
#include "AcInventoryDomain.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "AcCursorCertJournal.h"
#include "HAL/IConsoleManager.h"

namespace
{
	const FName WorldHoverOwner(TEXT("cursor.world_hover"));
	constexpr int32 WorldHoverPriority = 400;

	FAutoConsoleCommandWithWorld GCursorCertClearSelectionCmd(
		TEXT("ac.CursorCert.ClearSelectionFixture"),
		TEXT("Clear client selection through the production object-command channel."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				// Cert-only command: resolve PIE explicitly so the fixture remains
				// deterministic if invoked from any editor console route.
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				if (AcCursorCertUe_Enabled() && World != nullptr)
				{
					if (UAcBridgeSubsystem* Bridge =
						World->GetSubsystem<UAcBridgeSubsystem>())
					{
						Bridge->SendObjectCommand(AC_USE_VERB_SELECT, 0u);
					}
				}
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertBusyActionCmd(
		TEXT("ac.CursorCert.BusyAction"),
		TEXT("Drive/reset a certification busy fixture through production input: "
			"cast|use <id>, heal, or teleloc <cell x y z qw qx qy qz>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UAcBridgeSubsystem* Bridge = AcCursorCertUe_Enabled() && World != nullptr
					? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				bool bAccepted = false;
				uint64 Parsed = 0;
				if (Bridge != nullptr && Args.Num() == 1 &&
					Args[0].Equals(TEXT("heal"), ESearchCase::IgnoreCase))
				{
					bAccepted = Bridge->RequestChatCommand(TEXT("@heal"));
				}
				else if (Bridge != nullptr && Args.Num() == 9 &&
					Args[0].Equals(TEXT("teleloc"), ESearchCase::IgnoreCase))
				{
					FString Command = TEXT("@teleloc");
					for (int32 Index = 1; Index < Args.Num(); ++Index)
					{
						Command += TEXT(" ") + Args[Index];
					}
					bAccepted = Bridge->RequestChatCommand(Command);
				}
				else if (Bridge != nullptr && Args.Num() == 2)
				{
					const TCHAR* Begin = *Args[1];
					TCHAR* End = nullptr;
					Parsed = FCString::Strtoui64(Begin, &End, 10);
					const bool bValidId = End != Begin && End != nullptr && *End == 0 &&
						Parsed > 0 && Parsed <= MAX_uint32;
					const uint32 Id = static_cast<uint32>(Parsed);
					if (bValidId && Args[0].Equals(TEXT("cast"), ESearchCase::IgnoreCase))
					{
						bAccepted = Bridge->RequestSpellCast(Id);
					}
					else if (bValidId && Args[0].Equals(TEXT("use"), ESearchCase::IgnoreCase))
					{
						Bridge->SendObjectCommand(AC_USE_VERB_USE, Id);
						bAccepted = true;
					}
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_BUSY_ACTION kind=%s id=%llu accepted=%d"),
					Args.Num() > 0 ? *Args[0] : TEXT("missing"), Parsed, bAccepted ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertEquipmentActionCmd(
		TEXT("ac.CursorCert.EquipmentAction"),
		TEXT("Prepare a reversible stopped-pointer fixture: <nonce> equip|stow <iid> "
			"or <nonce> equip_exact <iid> <wield-location>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if ((World == nullptr || !World->IsPlayInEditor()) && GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				const FString Action = Args.Num() > 1 ? Args[1] : TEXT("missing");
				const TCHAR* NonceBegin = *Nonce;
				TCHAR* NonceEnd = nullptr;
				const uint64 ParsedNonce = FCString::Strtoui64(NonceBegin, &NonceEnd, 16);
				const bool bValidNonce = NonceEnd != NonceBegin && NonceEnd != nullptr &&
					*NonceEnd == 0 && ParsedNonce > 0 && ParsedNonce <= MAX_uint32;
				uint64 Parsed = 0;
				bool bValidId = false;
				if (Args.Num() >= 3)
				{
					const TCHAR* Begin = *Args[2];
					TCHAR* End = nullptr;
					Parsed = FCString::Strtoui64(Begin, &End, 10);
					bValidId = End != Begin && End != nullptr && *End == 0 &&
						Parsed > 0 && Parsed <= MAX_uint32;
				}
				uint64 ParsedLocation = 0;
				bool bValidLocation = false;
				if (Args.Num() == 4)
				{
					const TCHAR* Begin = *Args[3];
					TCHAR* End = nullptr;
					ParsedLocation = FCString::Strtoui64(Begin, &End, 10);
					bValidLocation = End != Begin && End != nullptr && *End == 0 &&
						ParsedLocation > 0 && ParsedLocation <= MAX_int64;
				}
				UAcBridgeSubsystem* Bridge = AcCursorCertUe_Enabled() && bValidNonce &&
					World != nullptr
					? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcInventoryDomain* Inventory = Bridge != nullptr
					? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
				bool bAccepted = false;
				if (Inventory != nullptr && bValidId &&
					Action.Equals(TEXT("equip"), ESearchCase::IgnoreCase))
				{
					bAccepted = Inventory->EquipItemAutomatic(static_cast<int64>(Parsed));
				}
				else if (Inventory != nullptr && bValidId && bValidLocation &&
					Action.Equals(TEXT("equip_exact"), ESearchCase::IgnoreCase))
				{
					bAccepted = Inventory->EquipItemExact(
						static_cast<int64>(Parsed), static_cast<int64>(ParsedLocation));
				}
				else if (Inventory != nullptr && bValidId &&
					Action.Equals(TEXT("stow"), ESearchCase::IgnoreCase))
				{
					bAccepted = Inventory->StowItem(static_cast<int64>(Parsed));
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_EQUIPMENT_ACTION nonce=%s action=%s iid=%llu "
						"wield=%llu accepted=%d"),
					*Nonce, *Action, Parsed, ParsedLocation, bAccepted ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertSemanticActionCmd(
		TEXT("ac.CursorCert.SemanticAction"),
		TEXT("Drive one nonce-bound production combat toggle: <nonce> combat|spell."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if ((World == nullptr || !World->IsPlayInEditor()) && GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				const FString NonceText = Args.Num() > 0 ? Args[0] : TEXT("0");
				const FString ModeText = Args.Num() > 1 ? Args[1] : TEXT("missing");
				const TCHAR* NonceBegin = *NonceText;
				TCHAR* NonceEnd = nullptr;
				const uint64 ParsedNonce = FCString::Strtoui64(NonceBegin, &NonceEnd, 16);
				const bool bValidNonce = NonceEnd != NonceBegin && NonceEnd != nullptr &&
					*NonceEnd == 0 && ParsedNonce > 0 && ParsedNonce <= MAX_uint32;
				const uint32 Nonce = bValidNonce ? static_cast<uint32>(ParsedNonce) : 0u;
				const uint32 Mode = ModeText.Equals(TEXT("combat"), ESearchCase::IgnoreCase)
					? AC_CURSOR_MODE_COMBAT
					: (ModeText.Equals(TEXT("spell"), ESearchCase::IgnoreCase)
						? AC_CURSOR_MODE_SPELL : AC_CURSOR_MODE_UNKNOWN);
				UAcBridgeSubsystem* Bridge = AcCursorCertUe_Enabled() && Nonce != 0 &&
					Mode != AC_CURSOR_MODE_UNKNOWN && World != nullptr
					? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
				if (Input != nullptr)
				{
					AcCursorCertUe_EmitSemanticAction(Mode, false, Nonce);
				}
				const bool bAccepted = Input != nullptr && Input->RequestCombatToggle(6);
				if (Input != nullptr)
				{
					AcCursorCertUe_EmitSemanticAction(Mode, bAccepted, Nonce);
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_SEMANTIC_ACTION nonce=%s mode=%u accepted=%d"),
					*NonceText, Mode, bAccepted ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertDpiMonitorActionCmd(
		TEXT("ac.CursorCert.DpiMonitorAction"),
		TEXT("Journal a nonce-bound preview-window DPI move: <nonce> request|accept <dpi> <left> <top> <right> <bottom>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if ((World == nullptr || !World->IsPlayInEditor()) && GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				const FString NonceText = Args.Num() > 0 ? Args[0] : TEXT("0");
				const FString PhaseText = Args.Num() > 1 ? Args[1] : TEXT("missing");
				const TCHAR* NonceBegin = *NonceText;
				TCHAR* NonceEnd = nullptr;
				const uint64 ParsedNonce = FCString::Strtoui64(NonceBegin, &NonceEnd, 16);
				const bool bValidNonce = NonceEnd != NonceBegin && NonceEnd != nullptr &&
					*NonceEnd == 0 && ParsedNonce > 0 && ParsedNonce <= MAX_uint32;
				auto ParseInt32 = [](const FString& Text, int32& OutValue)
				{
					const TCHAR* Begin = *Text;
					TCHAR* End = nullptr;
					const int64 Parsed = FCString::Strtoi64(Begin, &End, 10);
					if (End == Begin || End == nullptr || *End != 0 ||
						Parsed < MIN_int32 || Parsed > MAX_int32)
					{
						return false;
					}
					OutValue = static_cast<int32>(Parsed);
					return true;
				};
				int32 ParsedDpi = 0;
				int32 Left = 0;
				int32 Top = 0;
				int32 Right = 0;
				int32 Bottom = 0;
				const bool bValidNumbers = Args.Num() == 7 &&
					ParseInt32(Args[2], ParsedDpi) && ParseInt32(Args[3], Left) &&
					ParseInt32(Args[4], Top) && ParseInt32(Args[5], Right) &&
					ParseInt32(Args[6], Bottom) && ParsedDpi > 0 && Right > Left && Bottom > Top;
				const bool bRequest = PhaseText.Equals(TEXT("request"), ESearchCase::IgnoreCase);
				const bool bAccept = PhaseText.Equals(TEXT("accept"), ESearchCase::IgnoreCase);
				UGameInstance* GameInstance = AcCursorCertUe_Enabled() && bValidNonce &&
					bValidNumbers && (bRequest || bAccept) && World != nullptr
					? World->GetGameInstance() : nullptr;
				UMattekarCursorSubsystem* Cursor = GameInstance != nullptr
					? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
				const bool bAccepted = bAccept && Cursor != nullptr &&
					Cursor->IsInstalledDpiForCertification(static_cast<uint32>(ParsedDpi));
				if (Cursor != nullptr)
				{
					AcCursorCertUe_EmitDpiMonitorAction(
						static_cast<uint32>(ParsedDpi), FIntRect(Left, Top, Right, Bottom),
						bAccepted, static_cast<uint32>(ParsedNonce));
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_DPI_MONITOR_ACTION nonce=%s phase=%s dpi=%d "
						"left=%d top=%d right=%d bottom=%d accepted=%d"),
					*NonceText, *PhaseText, ParsedDpi, Left, Top, Right, Bottom,
					bAccepted ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertExternalFixtureActionCmd(
		TEXT("ac.CursorCert.ExternalFixtureAction"),
		TEXT("Create, use, close, examine, or delete the bounded external-drag fixture."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UAcBridgeSubsystem* Bridge = AcCursorCertUe_Enabled() && World != nullptr
					? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				const FString Action = Args.Num() > 1 ? Args[1] : TEXT("missing");
				uint64 Parsed = 0;
				bool bValidId = false;
				if (Args.Num() == 3)
				{
					const TCHAR* Begin = *Args[2];
					TCHAR* End = nullptr;
					Parsed = FCString::Strtoui64(Begin, &End, 10);
					bValidId = End != Begin && End != nullptr && *End == 0 &&
						Parsed > 0 && Parsed <= MAX_uint32;
				}
				bool bAccepted = false;
				if (Bridge != nullptr && Args.Num() == 3 &&
					Action.Equals(TEXT("create"), ESearchCase::IgnoreCase))
				{
					const FString& FixtureName = Args[2];
					bool bValidFixtureName =
						FixtureName.StartsWith(TEXT("MattekarCursorCert_")) &&
						FixtureName.Len() <= 48;
					for (int32 Index = 0; bValidFixtureName && Index < FixtureName.Len(); ++Index)
						{
							const TCHAR Character = FixtureName[Index];
							bValidFixtureName = FChar::IsAlnum(Character) || Character == TEXT('_');
						}
					if (bValidFixtureName)
					{
						bAccepted = Bridge->RequestChatCommand(FString::Printf(
							TEXT("@createnamed 1932 1 %s"), *FixtureName));
					}
				}
				else if (Bridge != nullptr && Args.Num() == 2 &&
					Action.Equals(TEXT("close"), ESearchCase::IgnoreCase))
				{
					if (UAcInventoryDomain* Inventory = Bridge->GetDomain<UAcInventoryDomain>())
					{
						bAccepted = Inventory->CloseExternalContainer();
					}
				}
				else if (Bridge != nullptr && bValidId &&
					Action.Equals(TEXT("use"), ESearchCase::IgnoreCase))
				{
					Bridge->SendObjectCommand(AC_USE_VERB_USE, static_cast<uint32>(Parsed));
					bAccepted = true;
				}
				else if (Bridge != nullptr && bValidId &&
					Action.Equals(TEXT("select"), ESearchCase::IgnoreCase))
				{
					Bridge->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Parsed));
					bAccepted = true;
				}
				else if (Bridge != nullptr && bValidId &&
					Action.Equals(TEXT("examine"), ESearchCase::IgnoreCase))
				{
					Bridge->SendObjectCommand(AC_USE_VERB_EXAMINE, static_cast<uint32>(Parsed));
					bAccepted = true;
				}
				else if (Bridge != nullptr && Args.Num() == 2 &&
					Action.Equals(TEXT("delete"), ESearchCase::IgnoreCase))
				{
					bAccepted = Bridge->RequestChatCommand(TEXT("@delete"));
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_EXTERNAL_ACTION nonce=%s action=%s id=%llu accepted=%d"),
					*Nonce, *Action, Parsed, bAccepted ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertSettingsActionCmd(
		TEXT("ac.CursorCert.SettingsAction"),
		TEXT("Drive the production ADR 0021 settings shell/cursor-size transaction."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				const uint32 ActionNonce = static_cast<uint32>(
					FCString::Strtoui64(*Nonce, nullptr, 16));
				const FString Action = Args.Num() > 1 ? Args[1] : TEXT("missing");
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
				UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
					? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
				UMattekarCursorSubsystem* Cursor = GameInstance != nullptr
					? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
				UAcSettingsModel* Model = Settings != nullptr
					? Settings->GetSettingsModel() : nullptr;
				bool bAccepted = false;
				const bool bCertificationEnabled = AcCursorCertUe_Enabled();
				int32 RequestedScale = 0;
				bool bValidScale = false;
				if (Args.Num() == 3)
				{
					const TCHAR* Begin = *Args[2];
					TCHAR* End = nullptr;
					RequestedScale = static_cast<int32>(FCString::Strtoi(Begin, &End, 10));
					bValidScale = End != Begin && End != nullptr && *End == 0 &&
						(RequestedScale == 100 || RequestedScale == 125 ||
						 RequestedScale == 150 || RequestedScale == 200);
				}
				if (bCertificationEnabled && Settings != nullptr &&
					(Action.Equals(TEXT("open"), ESearchCase::IgnoreCase) ||
					 Action.Equals(TEXT("open_cursor_size"), ESearchCase::IgnoreCase)))
				{
					AcCursorCertUe_EmitSettingsAction(true, false);
					bAccepted = Action.Equals(TEXT("open_cursor_size"), ESearchCase::IgnoreCase)
						? Settings->OpenSettings(TEXT("Accessibility"), TEXT("CursorSize"), true)
						: Settings->OpenSystemMenu();
					if (bAccepted) AcCursorCertUe_EmitSettingsAction(true, true);
				}
				else if (bCertificationEnabled && Settings != nullptr &&
					Action.Equals(TEXT("close"), ESearchCase::IgnoreCase))
				{
					AcCursorCertUe_EmitSettingsAction(false, false);
					Settings->CloseSystemMenu();
					bAccepted = !Settings->IsSystemMenuOpen();
					if (bAccepted) AcCursorCertUe_EmitSettingsAction(false, true);
				}
				else if (bCertificationEnabled && Settings != nullptr && Model != nullptr &&
					Cursor != nullptr &&
					bValidScale && Action.Equals(TEXT("preview_size"), ESearchCase::IgnoreCase))
				{
					AcCursorCertUe_EmitCursorSizeAction(
						EAcCursorCertCursorSizeAction::Preview, RequestedScale, false, ActionNonce);
					Settings->SetDraftCursorSizePercent(RequestedScale);
					bAccepted = Model->GetDraft().CursorSizePercent == RequestedScale &&
						Cursor->GetAccessibilityScalePercent() == RequestedScale;
					if (bAccepted)
					{
						AcCursorCertUe_EmitCursorSizeAction(
							EAcCursorCertCursorSizeAction::Preview, RequestedScale, true, ActionNonce);
					}
				}
				else if (bCertificationEnabled && Settings != nullptr && Model != nullptr &&
					Cursor != nullptr &&
					Action.Equals(TEXT("apply_size"), ESearchCase::IgnoreCase))
				{
					RequestedScale = Model->GetDraft().CursorSizePercent;
					AcCursorCertUe_EmitCursorSizeAction(
						EAcCursorCertCursorSizeAction::Apply, RequestedScale, false, ActionNonce);
					bAccepted = Settings->ApplyDraft() &&
						Model->GetCommitted().CursorSizePercent == RequestedScale &&
						Cursor->GetAccessibilityScalePercent() == RequestedScale;
					if (bAccepted)
					{
						AcCursorCertUe_EmitCursorSizeAction(
							EAcCursorCertCursorSizeAction::Apply, RequestedScale, true, ActionNonce);
					}
				}
				else if (bCertificationEnabled && Settings != nullptr && Model != nullptr &&
					Cursor != nullptr &&
					Action.Equals(TEXT("cancel_size"), ESearchCase::IgnoreCase))
				{
					RequestedScale = Model->GetCommitted().CursorSizePercent;
					AcCursorCertUe_EmitCursorSizeAction(
						EAcCursorCertCursorSizeAction::Cancel, RequestedScale, false, ActionNonce);
					Settings->CancelDraft();
					bAccepted = !Model->IsDirty() &&
						Model->GetDraft().CursorSizePercent == RequestedScale &&
						Cursor->GetAccessibilityScalePercent() == RequestedScale;
					if (bAccepted)
					{
						AcCursorCertUe_EmitCursorSizeAction(
							EAcCursorCertCursorSizeAction::Cancel, RequestedScale, true, ActionNonce);
					}
				}
				const int32 CommittedScale = Model != nullptr
					? Model->GetCommitted().CursorSizePercent : -1;
				const int32 DraftScale = Model != nullptr
					? Model->GetDraft().CursorSizePercent : -1;
				const FString CursorState = Cursor != nullptr
					? Cursor->DescribeState() : TEXT("cursor_unavailable=1");
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_SETTINGS_ACTION nonce=%s action=%s accepted=%d open=%d "
						"committed_scale=%d draft_scale=%d dirty=%d %s"),
					*Nonce, *Action, bAccepted ? 1 : 0,
					Settings != nullptr && Settings->IsSystemMenuOpen() ? 1 : 0,
					CommittedScale, DraftScale, Model != nullptr && Model->IsDirty() ? 1 : 0,
					*CursorState);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertOriginalViewFixtureCmd(
		TEXT("ac.CursorCert.DumpOriginalViewFixture"),
		TEXT("Log Original View mode and transport readiness for fixture setup."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				// Cert-only command: resolve PIE explicitly so the fixture remains
				// deterministic if invoked from any editor console route.
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UAcBridgeSubsystem* Bridge =
					World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcLegacyViewDomain* Legacy = Bridge != nullptr
					? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
				const bool bOriginal = Legacy != nullptr &&
					Legacy->GetMode() == EAcLegacyViewMode::Original;
				const bool bProducer = Legacy != nullptr && Legacy->IsProducerReady();
				const bool bInput = Legacy != nullptr && Legacy->IsInputReady();
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_OV_FIXTURE nonce=%s ok=%d original=%d producer=%d input=%d"),
					*Nonce, bOriginal && bProducer && bInput ? 1 : 0,
					bOriginal ? 1 : 0, bProducer ? 1 : 0, bInput ? 1 : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertOriginalViewActionCmd(
		TEXT("ac.CursorCert.OriginalViewAction"),
		TEXT("Enter or exit Original View through the production domain request path."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				const uint32 ActionNonce = static_cast<uint32>(
					FCString::Strtoui64(*Nonce, nullptr, 16));
				const FString Action = Args.Num() > 1 ? Args[1] : TEXT("missing");
				if ((World == nullptr || !World->IsPlayInEditor()) && GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UAcBridgeSubsystem* Bridge =
					World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcLegacyViewDomain* Legacy = Bridge != nullptr
					? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
				bool bAccepted = false;
				if (AcCursorCertUe_Enabled() && Legacy != nullptr &&
					Action.Equals(TEXT("enter"), ESearchCase::IgnoreCase))
				{
					AcCursorCertUe_EmitOriginalViewAction(true, false, ActionNonce);
					bAccepted = Legacy->RequestEnter();
					if (bAccepted) AcCursorCertUe_EmitOriginalViewAction(true, true, ActionNonce);
				}
				else if (AcCursorCertUe_Enabled() && Legacy != nullptr &&
					Action.Equals(TEXT("exit"), ESearchCase::IgnoreCase))
				{
					AcCursorCertUe_EmitOriginalViewAction(false, false, ActionNonce);
					Legacy->RequestExit(TEXT("cursor-cert-scale-cycle"));
					bAccepted = Legacy->GetMode() == EAcLegacyViewMode::Remastered;
					if (bAccepted) AcCursorCertUe_EmitOriginalViewAction(false, true, ActionNonce);
				}
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_OV_ACTION nonce=%s action=%s accepted=%d mode=%d generation=%u"),
					*Nonce, *Action, bAccepted ? 1 : 0,
					Legacy != nullptr ? static_cast<int32>(Legacy->GetMode()) : -1,
					Legacy != nullptr ? Legacy->GetInputModeGeneration() : 0u);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertOriginalViewEntryReadinessCmd(
		TEXT("ac.CursorCert.DumpOriginalViewEntryReadiness"),
		TEXT("Log every read-only Original View entry prerequisite."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				// Match the world that the production control command would act on.
				// Editor ExecConsole can supply the editor world, so only fall back
				// when the supplied world is not already the active PIE instance.
				if ((World == nullptr || !World->IsPlayInEditor()) && GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				UAcBridgeSubsystem* Bridge =
					World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				UAcLegacyViewDomain* Legacy = Bridge != nullptr
					? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
				const FString Readiness = Legacy != nullptr
					? Legacy->DescribeEntryReadiness()
					: TEXT("ok=0 reason=legacy_domain_unavailable");
				UE_LOG(LogAcCursor, Display,
					TEXT("AC_CURSOR_CERT_OV_ENTRY_READINESS nonce=%s %s"),
					*Nonce, *Readiness);
			}));
}

void UAcCursorDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	if (UGameInstance* GameInstance = Owner.GetWorld() != nullptr
		? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		CursorSubsystem = GameInstance->GetSubsystem<UMattekarCursorSubsystem>();
	}
}

void UAcCursorDomain::Deinitialize()
{
	OnBridgeLost();
	CursorSubsystem = nullptr;
	LegacyView = nullptr;
	Subsystem = nullptr;
}

void UAcCursorDomain::SetWorldHoverActive(bool bActive)
{
	if (!bActive)
	{
		WorldHoverIid = 0u;
	}
	if (bWorldHoverActive == bActive || CursorSubsystem == nullptr) return;
	bWorldHoverActive = bActive;
	if (bActive)
	{
		CursorSubsystem->SetRoleLease(
			WorldHoverOwner, AC_CURSOR_ROLE_ACTION, WorldHoverPriority, EMattekarCursorLeaseScope::LocalGameplay);
		CursorSubsystem->SetVisibilityLease(
			WorldHoverOwner, true, WorldHoverPriority, EMattekarCursorLeaseScope::LocalGameplay);
	}
	else
	{
		CursorSubsystem->ClearVisibilityLease(WorldHoverOwner);
		CursorSubsystem->ClearRoleLease(WorldHoverOwner);
	}
}

static uint32 NativeOriginalCursorMode(const UAcBridgeInput* Input)
{
	const EAcInputCombatModes CombatMode = Input ? Input->GetCombatMode() : EAcInputCombatModes::Peace;
	switch (CombatMode)
	{
	case EAcInputCombatModes::Magic:
		return AC_CURSOR_MODE_SPELL;
	case EAcInputCombatModes::Melee:
	case EAcInputCombatModes::Missile:
		return AC_CURSOR_MODE_COMBAT;
	default:
		return AC_CURSOR_MODE_DEFAULT;
	}
}

void UAcCursorDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (CursorSubsystem == nullptr || Subsystem == nullptr)
	{
		return;
	}
	const bool bOriginalPresentation = LegacyView &&
		LegacyView->GetNativePresentationMode() != EAcLegacyViewMode::Remastered;
	const bool bRetailHosted = LegacyView && LegacyView->IsRetailUiHosted();
	FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bNativeOriginal = bOriginalPresentation && bRetailHosted && Reader && Reader->IsNative();
	const UAcBridgeInput* Input = Subsystem->GetInputSource();
	// bSettled is the fully-Original mode only (not WaitingForFreshFrame) -- the C1c-3
	// cert-only signal for the OWNERSHIP ORIGINAL_VIEW_SETTLED flag + hidden-hit classifier.
	const bool bSettledOriginal = bOriginalPresentation &&
		LegacyView->GetMode() == EAcLegacyViewMode::Original;
	const TOptional<uint32> NativeMode = bNativeOriginal
		? TOptional<uint32>(NativeOriginalCursorMode(Input)) : TOptional<uint32>();
	CursorSubsystem->SetOriginalViewActive(bOriginalPresentation, bSettledOriginal, NativeMode);
	const bool bPointerUnavailable = (bOriginalPresentation && !bRetailHosted) ||
		!Ctx.bInWorld || Ctx.PlayerGuid == 0u ||
		(Input && (Input->IsMouseLook() || Input->IsCameraOrbitDragging()));
	const bool bPointerOverHostedUi = !bPointerUnavailable && bNativeOriginal &&
		FSlateApplication::IsInitialized() &&
		UAcHudPanel::IsPointerOverHud(FSlateApplication::Get().GetCursorPos());
	if (bPointerUnavailable || bPointerOverHostedUi)
	{
		// Mouse-look picks at view center. Hosted UI owns the free pointer where it blocks world input.
		SetWorldHoverActive(false);
		NextWorldHoverPickSeconds = 0.0;
		NextStationaryWorldHoverPickSeconds = 0.0;
		bHaveWorldHoverPointer = false;
	}
	else
	{
		APlayerController* PlayerController = Ctx.World != nullptr
			? Ctx.World->GetFirstPlayerController() : nullptr;
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (PlayerController == nullptr ||
			!PlayerController->GetMousePosition(MouseX, MouseY))
		{
			SetWorldHoverActive(false);
			bHaveWorldHoverPointer = false;
		}
		else
		{
			const FVector2D Pointer(MouseX, MouseY);
			const bool bPointerMoved = !bHaveWorldHoverPointer ||
				!Pointer.Equals(LastWorldHoverPointer, 0.5f);
			const double Now = FPlatformTime::Seconds();
			if (Now >= NextWorldHoverPickSeconds &&
				(bPointerMoved || Now >= NextStationaryWorldHoverPickSeconds))
			{
				const uint32 PickedIid = Subsystem->PickUseTargetUnderCursor(Ctx.PlayerGuid);
				SetWorldHoverActive((!bOriginalPresentation || bNativeOriginal) && PickedIid != 0u);
				WorldHoverIid = PickedIid;
				LastWorldHoverPointer = Pointer;
				bHaveWorldHoverPointer = true;
				NextWorldHoverPickSeconds = Now + 0.05;
				// A slow stationary refresh catches camera and moving-object changes without
				// paying the full bounds sweep and complex traces at 20 Hz while idle.
				NextStationaryWorldHoverPickSeconds = Now + 0.25;
			}
		}
	}
	if (Reader && Reader->IsNative())
	{
		// Native keeps the local hover role and leaves the retail cursor lane unavailable.
		// Clearing a nonexistent retail commit every lobby tick reinstalls the cursor.
		return;
	}
	if (Ctx.BridgeEpoch == 0u || Reader == nullptr)
	{
		OnBridgeLost();
		return;
	}
	if (AcceptedBridgeEpoch != 0u && AcceptedBridgeEpoch != Ctx.BridgeEpoch)
	{
		CursorSubsystem->ClearClientCommit(AcceptedBridgeEpoch);
		LastCursorSeq = 0u;
	}
	AcceptedBridgeEpoch = Ctx.BridgeEpoch;
	FAcCursorCommit Commit;
	if (Reader->ReadCursorState(LastCursorSeq, Ctx.BridgeEpoch, Commit))
	{
		CursorSubsystem->UpdateClientCommit(Commit);
	}
}

void UAcCursorDomain::OnBridgeLost()
{
	if (CursorSubsystem != nullptr)
	{
		SetWorldHoverActive(false);
		CursorSubsystem->ClearClientCommit(AcceptedBridgeEpoch);
		CursorSubsystem->SetOriginalViewActive(false);
	}
	LastCursorSeq = 0u;
	AcceptedBridgeEpoch = 0u;
	NextWorldHoverPickSeconds = 0.0;
	NextStationaryWorldHoverPickSeconds = 0.0;
	bHaveWorldHoverPointer = false;
}
