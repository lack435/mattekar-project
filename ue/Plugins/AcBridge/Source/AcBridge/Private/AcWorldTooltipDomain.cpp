#include "AcWorldTooltipDomain.h"
#include "AcSettingsDomain.h"
#include "AcPlayerOptionCatalog.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcCursorDomain.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcFrameContext.h"
#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcItemExamineLines.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNameplateDomain.h"
#include "AcPreWorldModel.h"
#include "AcSpellDragOperation.h"
#include "AcTeleportGate.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "AcWorldTooltipWidget.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "MattekarPlayerSettings.h"
#include "Slate/UMGDragDropOp.h"
#include "ac_bridge_protocol.h"

void UAcWorldTooltipDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	Cursor = Owner.GetDomain<UAcCursorDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	Nameplates = Owner.GetDomain<UAcNameplateDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcWorldTooltipDomain::Deinitialize()
{
	TeardownWidget();
	Hover.Reset();
	NameQuery.Reset();
	ActivePose.Reset();
	RetailHover.Reset();
	LegacyView = nullptr;
	Nameplates = nullptr;
	TeleportGate = nullptr;
	Cursor = nullptr;
	UiModel = nullptr;
	Subsystem = nullptr;
}

void UAcWorldTooltipDomain::OnBridgeLost()
{
	Hover.Reset();
	NameQuery.Reset();
	ShownIid = 0u;
	RetailHover.Reset();
	HideWidget();
}

void UAcWorldTooltipDomain::SetPose(const FAcWorldTooltipPose& Pose)
{
	ActivePose = Pose;
	// A pose shows at once: no dwell, and the lines are built on the next tick.
	LastFacts = FAcWorldTooltipFacts();
	LastBuildSeconds = 0.0;
}

void UAcWorldTooltipDomain::ClearPose()
{
	ActivePose.Reset();
	Hover.Reset();
	RetailHover.Reset();
	ShownIid = 0u;
	HideWidget();
}

bool UAcWorldTooltipDomain::IsSuppressed(const FAcFrameContextV2& Ctx) const
{
	if (Ctx.BridgeEpoch == 0u || Ctx.PlayerGuid == 0u || Subsystem == nullptr)
	{
		return true;
	}
	if (LegacyView && LegacyView->GetNativePresentationMode() != EAcLegacyViewMode::Remastered &&
		!LegacyView->IsRetailUiHosted())
	{
		return true;
	}
	if (TeleportGate && TeleportGate->IsHolding())
	{
		return true;
	}
	if (const UAcBridgeInput* Input = Subsystem->GetInputSource();
		Input != nullptr && (Input->IsMouseLook() || Input->IsCameraOrbitDragging() || Input->GetGamepadWheel().IsOpen()))
	{
		return true;
	}
	return !FSlateApplication::IsInitialized();
}

uint32 UAcWorldTooltipDomain::UpdateShownForPointer(double Now, uint32 CandidateIid, const FVector2D& PointerScreen,
	bool bDragDropping, bool bSuppressed)
{
	// An item drag carries its own picture; the HUD (a window, a bar) has its own tooltips. The world
	// tooltip registers no pointer blocker, so its own plate under the pointer never counts here.
	const bool bBlocked = bSuppressed || bDragDropping || UAcHudPanel::IsPointerOverHud(PointerScreen);
	return Hover.Update(Now, CandidateIid, bBlocked);
}

void UAcWorldTooltipDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	RetailHover.Reset();
	// The character list names the characters; in world the roster is gone, so keep what it said.
	RememberPlayerNames(Subsystem != nullptr ? Subsystem->GetPreWorldModel() : nullptr, Ctx.PlayerGuid);
	// ADR 0046 P5-4: the name query's answer for the player is kept (the prune may drop it), so the layout
	// profile can name its character (FindOwnName); until something names the player it is asked about.
	if (Ctx.PlayerGuid != 0u && !KnownPlayerNames.Contains(Ctx.PlayerGuid))
	{
		const FAcWorldNameEntry* Own = NameQuery.Find(Ctx.PlayerGuid);
		if (Own != nullptr && Own->IsNamed())
		{
			KnownPlayerNames.Add(Ctx.PlayerGuid, Own->Name);
		}
	}
	UnnamedPlayerIid = Ctx.bInWorld && FindPlayerName(Ctx.PlayerGuid).IsEmpty() ? Ctx.PlayerGuid : 0u;
	if (!Ctx.bInWorld)
	{
		Hover.Reset();
		NameQuery.Reset();
		ShownIid = 0u;
		SelectionCreatureIid = 0u;
		ActivePose.Reset();
		TeardownWidget();
		return;
	}
	TickPlayerIid = Ctx.PlayerGuid;
	SelectionCreatureIid = FindSelectionCreatureIid(Ctx.Frame);
	const double Now = FPlatformTime::Seconds();
	FAcBridgeInputWriter* Writer = Subsystem && Subsystem->GetInputSource()
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	KeptSelectionIid = FindSelectionNeedingCount(Ctx.PlayerGuid, Ctx.Frame);
	const uint32 BackgroundIid = FindBackgroundNameIid(Now);
	if (LegacyView && LegacyView->IsRetailUiHosted())
	{
		TickRetailHover(Ctx, Writer, BackgroundIid, Now);
		return;
	}
	const EAcWorldTooltipAnchor Anchor = ActivePose.IsSet() && ActivePose->Anchor.IsSet() ? ActivePose->Anchor.GetValue()
		: UMattekarPlayerSettings::Get()->GetWorldTooltipAnchor();
	bool bDisplayWorldTooltips = true;
	if (const UAcSettingsDomain* Settings = Subsystem->GetDomain<UAcSettingsDomain>())
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bDisplayWorldTooltips);
	}
	if (Anchor == EAcWorldTooltipAnchor::Off || !bDisplayWorldTooltips)
	{
		Hover.Reset();
		ShownIid = 0u;
		HideWidget();
		// #2299: the target frame's title and Take Some still read the selection's name and count.
		TickNameQuery(Ctx.BridgeEpoch, GetStackSignal(), Ctx.Frame, Writer, BackgroundIid, Now);
		return;
	}
	if (ActivePose.IsSet())
	{
		ShownIid = ActivePose->Iid;
	}
	else
	{
		uint32 Candidate = Cursor != nullptr && Cursor->IsWorldHoverActive() ? Cursor->GetWorldHoverIid() : 0u;
		const bool bSuppressed = IsSuppressed(Ctx);
		const bool bSlate = !bSuppressed && FSlateApplication::IsInitialized();
		const FVector2D Pointer = bSlate ? FSlateApplication::Get().GetCursorPos() : FVector2D(FVector2D::ZeroVector);
		if (Candidate == 0u && bSlate && Nameplates != nullptr)
		{
			// #2345: a plate's estimated-effects row names its creature (the plate floats over its head, off its mesh).
			Candidate = Nameplates->FindEstimateRowAt(Pointer);
		}
		ShownIid = UpdateShownForPointer(Now, Candidate, Pointer,
			bSlate && FSlateApplication::Get().IsDragDropping(), bSuppressed);
	}
	if (ShownIid == 0u && !ActivePose.IsSet())
	{
		TickNameQuery(Ctx.BridgeEpoch, GetStackSignal(), Ctx.Frame, Writer, BackgroundIid, Now);
		HideWidget();
		return;
	}
	FAcWorldTooltipFacts Facts = GatherFacts(ShownIid, Ctx.PlayerGuid, Ctx.Frame);
	if (ActivePose.IsSet())
	{
		ApplyPose(ActivePose.GetValue(), Facts);
	}
	// Nothing named it, or it may be a stack whose client name wins: ask the bridge (one request in
	// flight; a cached answer is not asked again until the stack signal marks it stale).
	const bool bNeedsClientName = Facts.Name.IsEmpty() || PrefersClientName(Facts.Kind);
	// A hovered name already cached leaves the turn to the selection's stack (#2299), so a stale count
	// there is asked again while the pointer rests on another item.
	TickNameQuery(Ctx.BridgeEpoch, GetStackSignal(), Ctx.Frame, Writer,
		bNeedsClientName && NameQuery.ShouldRequest(ShownIid, Now) ? ShownIid : BackgroundIid, Now);
	// Rebuilt at once for another object, else at most four times a second while its facts change.
	const bool bNewObject = Facts.Iid != LastFacts.Iid;
	if (bNewObject || (Facts != LastFacts && Now - LastBuildSeconds >= RebuildIntervalSeconds))
	{
		LastFacts = Facts;
		LastContent = AcWorldTooltipContent::Build(Facts);
		LastBuildSeconds = Now;
	}
	if (LastContent.IsEmpty())
	{
		HideWidget();
		return;
	}
	EnsureWidget();
	if (Widget != nullptr)
	{
		FLinearColor Accent = FLinearColor::White;
		const bool bAccent = UiModel != nullptr && UiModel->FindContactAccent(ShownIid, Accent);
		Widget->Show(LastContent, bAccent ? TOptional<FLinearColor>(Accent) : TOptional<FLinearColor>(),
			Anchor, ActivePose.IsSet() ? ActivePose->CursorUnits : TOptional<FVector2D>(), LastFacts.Level,
			LastFacts.bLevelExpected);
	}
}

static bool IsWorldTooltipItemDrag(FSlateApplication& Slate)
{
	const TSharedPtr<FDragDropOperation> Drag = Slate.GetDragDroppingContent();
	if (!Drag || !Drag->IsOfType<FUMGDragDropOp>())
	{
		return false;
	}
	const UDragDropOperation* Operation = StaticCastSharedPtr<FUMGDragDropOp>(Drag)->GetOperation();
	return Cast<UAcCursorLeasedDragOperation>(Operation) && !Cast<UAcSpellDragOperation>(Operation);
}

void UAcWorldTooltipDomain::TickRetailHover(const FAcFrameContextV2& Ctx, FAcBridgeInputWriter* Writer,
	uint32 BackgroundIid, double Now)
{
	Hover.Reset();
	ShownIid = 0u;
	HideWidget();
	uint32 Candidate = 0u;
	bool bItemDrag = false;
	FVector2D Pointer(FVector2D::ZeroVector);
	if (!IsSuppressed(Ctx) && Ctx.World)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Pointer = Slate.GetCursorPos();
		if (ActivePose && ActivePose->CursorUnits)
		{
			Pointer = UWidgetLayoutLibrary::GetViewportWidgetGeometry(Ctx.World)
				.LocalToAbsolute(*ActivePose->CursorUnits);
		}
		bItemDrag = IsWorldTooltipItemDrag(Slate);
		if ((!Slate.IsDragDropping() || bItemDrag) && !UAcHudPanel::IsPointerOverHud(Pointer))
		{
			if (ActivePose)
			{
				Candidate = ActivePose->Iid;
			}
			else if (bItemDrag)
			{
				// Slate owns the pointer during a drag. The viewport hover pick has no mouse position then.
				Candidate = Subsystem->PickUseTargetAtScreenPosition(Ctx.PlayerGuid, Pointer);
			}
			else if (Cursor)
			{
				Candidate = Cursor->GetWorldHoverIid();
			}
		}
	}
	TickNameQuery(Ctx.BridgeEpoch, GetStackSignal(), Ctx.Frame, Writer,
		Candidate != 0u && NameQuery.ShouldRequest(Candidate, Now) ? Candidate : BackgroundIid, Now);
	if (Candidate == 0u)
	{
		return;
	}
	FAcWorldTooltipFacts Facts = GatherFacts(Candidate, Ctx.PlayerGuid, Ctx.Frame);
	ApplyQueriedName(NameQuery.Find(Candidate), true, Facts);
	if (ActivePose)
	{
		ApplyPose(*ActivePose, Facts);
	}
	if (!Facts.Name.IsEmpty())
	{
		RetailHover = FRetailHover{Candidate, MoveTemp(Facts.Name), Pointer, ActivePose.IsSet(), bItemDrag};
	}
}

void UAcWorldTooltipDomain::ApplyPose(const FAcWorldTooltipPose& Pose, FAcWorldTooltipFacts& InOutFacts)
{
	if (!Pose.Name.IsEmpty())
	{
		InOutFacts.Name = Pose.Name;
	}
	if (Pose.Kind.IsSet())
	{
		InOutFacts.Kind = Pose.Kind.GetValue();
		InOutFacts.bLevelExpected = InOutFacts.Kind == EAcWorldTooltipKind::Creature ||
			InOutFacts.Kind == EAcWorldTooltipKind::Self;
	}
	if (Pose.HealthPercent.IsSet())
	{
		InOutFacts.bSelected = true;
		InOutFacts.bHealthKnown = true;
		InOutFacts.HealthFraction = FMath::Clamp(Pose.HealthPercent.GetValue(), 0, 100) / 100.0f;
		// The posed health wins over a live one (an appraisal's or the player's current / max).
		InOutFacts.Health = FAcWorldTooltipVital();
	}
	if (Pose.Level.IsSet())
	{
		InOutFacts.Level = Pose.Level.GetValue();
	}
}

static bool AcWorldTooltipIsCreature(const AcBridgeFrame& Frame, uint32 Iid)
{
	const uint32 Count = FMath::Min<uint32>(Frame.header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		if (Frame.objects[Index].object_id == Iid)
		{
			return (Frame.objects[Index].flags & AC_OBJ_IS_CREATURE) != 0u;
		}
	}
	return false;
}

uint32 UAcWorldTooltipDomain::FindSelectionCreatureIid(const AcBridgeFrame* Frame) const
{
	const FAcUiSelection* Selection = UiModel != nullptr ? &UiModel->GetSelection() : nullptr;
	if (Frame == nullptr || Selection == nullptr || !Selection->bValid || !Selection->bHasTarget ||
		Selection->SelectedIid <= 0 || Selection->SelectedIid > MAX_uint32)
	{
		return 0u;
	}
	const uint32 Iid = static_cast<uint32>(Selection->SelectedIid);
	return AcWorldTooltipIsCreature(*Frame, Iid) ? Iid : 0u;
}

int32 UAcWorldTooltipDomain::FindKnownLevel(uint32 Iid) const
{
	if (Iid != 0u && Iid == TickPlayerIid)
	{
		const UAcCharacterModel* Character = Subsystem != nullptr ? Subsystem->GetCharacterModel() : nullptr;
		return Character != nullptr ? Character->GetLevel() : 0;
	}
	return UiModel != nullptr ? UiModel->FindKnownLevel(Iid) : 0;
}

uint32 UAcWorldTooltipDomain::FindLevelWantedIid(uint32 PlayerIid, const AcBridgeFrame* Frame,
	TFunctionRef<bool(uint32)> CanAsk) const
{
	if (UiModel == nullptr || Frame == nullptr)
	{
		return 0u;
	}
	const auto IsUnknownCreature = [this, PlayerIid, Frame, &CanAsk](uint32 Iid)
	{
		if (Iid == 0u || Iid == PlayerIid || !CanAsk(Iid))
		{
			return false;
		}
		// v163: a portal the name query has named, until an appraisal has answered for it (failed ones too, and
		// whether or not a detail record was kept), so each is asked about once a session.
		if (IsQueriedPortal(Iid))
		{
			return !UiModel->IsPortalAppraised(Iid);
		}
		return !UiModel->IsCreatureLevelKnown(Iid) && AcWorldTooltipIsCreature(*Frame, Iid);
	};
	if (IsUnknownCreature(ShownIid))
	{
		return ShownIid;
	}
	const FAcUiSelection& Selection = UiModel->GetSelection();
	const uint32 SelectedIid = Selection.bValid && Selection.bHasTarget && Selection.SelectedIid > 0 &&
		Selection.SelectedIid <= MAX_uint32 ? static_cast<uint32>(Selection.SelectedIid) : 0u;
	return IsUnknownCreature(SelectedIid) ? SelectedIid : 0u;
}

FString UAcWorldTooltipDomain::FindPlayerName(uint32 PlayerIid) const
{
	if (UiModel != nullptr)
	{
		const FAcUiSelection& Selection = UiModel->GetSelection();
		if (Selection.bValid && Selection.SelectedIid == PlayerIid && !Selection.Name.IsEmpty())
		{
			return Selection.Name;
		}
	}
	// The radar leaves the player out and the roster is cleared in world: the name the roster (or a
	// selection of the player) gave before, else none here; GatherFacts falls back to the bridge name
	// query (#2199), which names the player too.
	const FString* Known = KnownPlayerNames.Find(PlayerIid);
	return Known != nullptr ? *Known : FString();
}

void UAcWorldTooltipDomain::RememberPlayerNames(const UAcPreWorldModel* PreWorld, uint32 PlayerIid)
{
	if (PreWorld != nullptr)
	{
		for (const FAcPreWorldIdentityValue& Identity : PreWorld->GetIdentities())
		{
			const FString& Name = !Identity.DisplayName.IsEmpty() ? Identity.DisplayName : Identity.RawName;
			if (Identity.Gid > 0 && Identity.Gid <= MAX_uint32 && !Name.IsEmpty())
			{
				KnownPlayerNames.Add(static_cast<uint32>(Identity.Gid), Name);
			}
		}
	}
	if (UiModel != nullptr && PlayerIid != 0u)
	{
		const FAcUiSelection& Selection = UiModel->GetSelection();
		if (Selection.bValid && Selection.SelectedIid == static_cast<int64>(PlayerIid) && !Selection.Name.IsEmpty())
		{
			KnownPlayerNames.Add(PlayerIid, Selection.Name);
		}
	}
}

FAcWorldTooltipFacts UAcWorldTooltipDomain::GatherFacts(uint32 Iid, uint32 PlayerIid, const AcBridgeFrame* Frame) const
{
	FAcWorldTooltipFacts Facts;
	Facts.Iid = Iid;
	if (Iid == 0u)
	{
		return Facts;
	}
	const bool bSelf = PlayerIid != 0u && Iid == PlayerIid;
	if (bSelf)
	{
		Facts.Kind = EAcWorldTooltipKind::Self;
	}
	else if (Frame != nullptr)
	{
		const uint32 Count = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcObject& Object = Frame->objects[Index];
			if (Object.object_id != Iid)
			{
				continue;
			}
			Facts.Kind = (Object.flags & AC_OBJ_IS_PLAYER) != 0u ? EAcWorldTooltipKind::Self
				: (Object.flags & AC_OBJ_IS_CREATURE) != 0u ? EAcWorldTooltipKind::Creature
				: (Object.flags & AC_OBJ_IS_DOOR) != 0u ? EAcWorldTooltipKind::Door
				: (Object.flags & AC_OBJ_IS_ITEM) != 0u ? EAcWorldTooltipKind::Item
				: EAcWorldTooltipKind::Unknown;
			break;
		}
	}
	// Creatures and players have a level (the frame's flags; the player is Self).
	Facts.bLevelExpected = Facts.Kind == EAcWorldTooltipKind::Creature || Facts.Kind == EAcWorldTooltipKind::Self;
	// Decided on the frame's kind, before the queried item type fills an unknown one.
	const bool bClientNameWins = PrefersClientName(Facts.Kind);
	if (bSelf)
	{
		Facts.Name = FindPlayerName(PlayerIid);
	}
	if (Facts.Name.IsEmpty())
	{
		if (const UAcInventoryDomain* Inventory = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr)
		{
			Facts.Name = Inventory->FindObjectName(Iid);
		}
	}
	if (UiModel == nullptr)
	{
		ApplyQueriedName(NameQuery.Find(Iid), bClientNameWins, Facts);
		return Facts;
	}
	const FAcUiAppraisal& Appraisal = UiModel->GetLastAppraisal();
	const bool bAppraised = Appraisal.Iid == static_cast<int64>(Iid) && Appraisal.bSuccess;
	if (Facts.Name.IsEmpty() && bAppraised && Appraisal.bHasName)
	{
		Facts.Name = Appraisal.Name;
	}
	ApplyQueriedName(NameQuery.Find(Iid), bClientNameWins, Facts);
	const FAcUiSelection& Selection = UiModel->GetSelection();
	if (Selection.bValid && Selection.bHasTarget && Selection.SelectedIid == static_cast<int64>(Iid))
	{
		Facts.bSelected = true;
		Facts.bHealthKnown = Selection.bHealthValid;
		Facts.HealthFraction = Selection.HealthFraction;
	}
	if (bSelf)
	{
		if (const UAcCharacterModel* Character = Subsystem != nullptr ? Subsystem->GetCharacterModel() : nullptr)
		{
			Facts.Level = Character->GetLevel();
		}
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		if (Vitals.bValid)
		{
			Facts.Health = {Vitals.HealthCurrent, Vitals.HealthMax};
			Facts.Stamina = {Vitals.StaminaCurrent, Vitals.StaminaMax};
			Facts.Mana = {Vitals.ManaCurrent, Vitals.ManaMax};
		}
	}
	else if (bAppraised && Appraisal.bHasCreature)
	{
		Facts.Health = {Appraisal.CreatureHealth, Appraisal.CreatureHealthMax};
		Facts.Stamina = {Appraisal.CreatureStamina, Appraisal.CreatureStaminaMax};
		Facts.Mana = {Appraisal.CreatureMana, Appraisal.CreatureManaMax};
	}
	if (!bSelf)
	{
		Facts.Level = UiModel->FindKnownLevel(Iid);
	}
	if (Nameplates != nullptr && !bSelf)
	{
		Facts.EstimatedEffects = Nameplates->DescribeEstimates(Iid);
	}
	if (!bSelf && Facts.Kind != EAcWorldTooltipKind::Creature)
	{
		ApplyPortalDetail(Iid, Facts);
	}
	return Facts;
}

bool UAcWorldTooltipDomain::IsQueriedPortal(uint32 Iid) const
{
	const FAcWorldNameEntry* Entry = NameQuery.Find(Iid);
	return Entry != nullptr && (Entry->ItemType & ItemTypePortal) != 0u;
}

void UAcWorldTooltipDomain::ApplyPortalDetail(uint32 Iid, FAcWorldTooltipFacts& InOutFacts) const
{
	const UAcInventoryDomain* Inventory = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryDetail Detail;
	if (Model == nullptr || !Model->GetItemDetail(static_cast<int64>(Iid), Detail) ||
		Detail.State != EAcUiInventoryDetailState::Known)
	{
		return;
	}
	const FAcItemUse& Use = Detail.Extras.Use;
	InOutFacts.LevelRestriction = AcItemExamineLines::LevelRestriction(Use);
	if (!InOutFacts.LevelRestriction.IsEmpty())
	{
		const UAcCharacterModel* Character = Subsystem->GetCharacterModel();
		InOutFacts.bOutsideLevelRestriction = Character != nullptr && Character->IsValid() &&
			AcItemExamineLines::IsOutsideLevelRestriction(Use, Character->GetLevel());
	}
	if (Use.Has(AC_ITEM_USE_PORTAL))
	{
		InOutFacts.bNoSummon = (Use.PortalBitmask & AC_PORTAL_NO_SUMMON) != 0u;
		InOutFacts.bNoRecall = (Use.PortalBitmask & AC_PORTAL_NO_RECALL) != 0u;
	}
}

void UAcWorldTooltipDomain::ApplyQueriedName(const FAcWorldNameEntry* Entry, bool bClientNameWins,
	FAcWorldTooltipFacts& InOutFacts)
{
	if (!Entry)
	{
		return;
	}
	// An item's client name (NAME_APPROPRIATE: the plural for a stack of more than one) wins over the
	// radar's singular, so the same stack reads the same whichever source has it (#2214).
	if (InOutFacts.Name.IsEmpty() || (bClientNameWins && Entry->IsNamed()))
	{
		InOutFacts.Name = Entry->Name;
	}
	// No object flag said what it is (a corpse, a chest): the weenie's item type does.
	if (InOutFacts.Kind == EAcWorldTooltipKind::Unknown && Entry->ItemType != 0u)
	{
		InOutFacts.Kind = (Entry->ItemType & ItemTypeCreature) != 0u ? EAcWorldTooltipKind::Creature
			: EAcWorldTooltipKind::Item;
	}
}

int32 UAcWorldTooltipDomain::FindGroundStackCount(uint32 Iid) const
{
	const UAcInventoryDomain* Inventory = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
	const FAcWorldNameEntry* Entry = NameQuery.Find(Iid);
	if (Inventory == nullptr || Entry == nullptr || !Entry->IsSplittableStack() ||
		!Inventory->IsGroundObject(static_cast<int64>(Iid)))
	{
		return 0;
	}
	return static_cast<int32>(FMath::Min<uint32>(Entry->StackSize, static_cast<uint32>(MAX_int32)));
}

uint32 UAcWorldTooltipDomain::FindBackgroundNameIid(double Now) const
{
	// #2301: the stack a quantity prompt names is asked about before the selection's.
	if (WantedStackIid != 0u && NameQuery.ShouldRequest(WantedStackIid, Now))
	{
		return WantedStackIid;
	}
	// #5403: then a hovered item slot's stack, whose plural its retail tooltip shows.
	if (HoveredStackIid != 0u && NameQuery.ShouldRequest(HoveredStackIid, Now))
	{
		return HoveredStackIid;
	}
	if (KeptSelectionIid != 0u && NameQuery.ShouldRequest(KeptSelectionIid, Now))
	{
		return KeptSelectionIid;
	}
	// P5-4: then the player's own name while nothing has named it (a selection already named never starves it).
	return UnnamedPlayerIid != 0u && NameQuery.ShouldRequest(UnnamedPlayerIid, Now) ? UnnamedPlayerIid : KeptSelectionIid;
}

FAcWorldStackName UAcWorldTooltipDomain::FindStackName(uint32 Iid) const
{
	const FAcWorldNameEntry* Entry = Iid != 0u ? NameQuery.Find(Iid) : nullptr;
	if (!Entry || !Entry->IsNamed())
	{
		return {};
	}
	return {Entry->StackSize, Entry->MaxStackSize, Entry->StackSize > 1u ? Entry->Name : FString()};
}

uint32 UAcWorldTooltipDomain::FindSelectionNeedingCount(uint32 PlayerIid, const AcBridgeFrame* Frame) const
{
	const UAcInventoryDomain* Inventory = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
	if (UiModel == nullptr || Inventory == nullptr || Frame == nullptr)
	{
		return 0u;
	}
	const FAcUiSelection& Selection = UiModel->GetSelection();
	if (!Selection.bValid || !Selection.bHasTarget || Selection.SelectedIid <= 0 ||
		Selection.SelectedIid > 0xFFFFFFFFll || Selection.SelectedIid == static_cast<int64>(PlayerIid))
	{
		return 0u;
	}
	// #2299: a stack the player holds, or one in the open container (neither is in the frame).
	FAcUiInventoryItem Item;
	if (const UAcUiInventoryModel* Model = Inventory->GetModel();
		Model && (Model->FindItem(Selection.SelectedIid, Item) || Model->FindExternalItem(Selection.SelectedIid, Item)))
	{
		return !Item.bContainerSlot && Item.StackSize > 1 ? static_cast<uint32>(Selection.SelectedIid) : 0u;
	}
	// Vendor goods are not ground objects. Their queried display stack also drives the retail
	// toolbar's quantity and the vendor quote, even when the wire description says one item.
	FAcUiVendorItem Good;
	if (const UAcUiInventoryModel* Model = Inventory->GetModel(); Model && Model->FindVendorGoods(Selection.SelectedIid, Good))
	{
		return static_cast<uint32>(Selection.SelectedIid);
	}
	if (!Inventory->IsGroundObject(Selection.SelectedIid))
	{
		return 0u;
	}
	const uint32 Iid = static_cast<uint32>(Selection.SelectedIid);
	const uint32 Count = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcObject& Object = Frame->objects[Index];
		if (Object.object_id == Iid)
		{
			constexpr uint32 NotAStack = AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE | AC_OBJ_IS_DOOR;
			return (Object.flags & NotAStack) == 0u ? Iid : 0u;
		}
	}
	return 0u;
}

uint64 UAcWorldTooltipDomain::GetInventoryGeneration() const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	return Model && Model->IsValid() && Model->GetGeneration() > 0 ? static_cast<uint64>(Model->GetGeneration()) : 0u;
}

uint64 UAcWorldTooltipDomain::GetStackSignal() const
{
	// #2299: the open container's generation joins the player's, so a selected stack in a chest or a corpse
	// is asked again when that container changes as an owned one is when the inventory does.
	const uint64 InventoryGeneration = GetInventoryGeneration();
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	const int64 ExternalGeneration = Model ? Model->GetExternalContainer().Generation : 0;
	if (InventoryGeneration == 0u)
	{
		return 0u;
	}
	return InventoryGeneration ^ (static_cast<uint64>(ExternalGeneration > 0 ? ExternalGeneration : 0) << 40);
}

void UAcWorldTooltipDomain::TickNameQuery(uint32 BridgeEpoch, uint64 InventoryGeneration, const AcBridgeFrame* Frame,
	FAcBridgeInputWriter* Writer, uint32 NeededIid, double Now)
{
	NameQuery.SetEpoch(BridgeEpoch);
	NameQuery.ObserveStackSignal(InventoryGeneration);
	// The native backend has no bridge to ask: its session answers from its own world state (#5706).
	const UAcLobbyDomain* Lobby = Subsystem != nullptr ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const UAcLobbyDomain* NativeLobby = Lobby != nullptr && Lobby->IsNativeBackend() ? Lobby : nullptr;
	if (BridgeEpoch == 0u || (NativeLobby == nullptr && Writer == nullptr))
	{
		return;
	}
	if (NativeLobby == nullptr && NameQuery.GetInFlightSeq() != 0u)
	{
		FAcWorldNameAckState Ack;
		if (Writer->ReadWorldNameAck(Ack))
		{
			const TConstArrayView<AcObject> WorldObjects = Frame
				? MakeArrayView(Frame->objects, FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS))
				: TConstArrayView<AcObject>();
			NameQuery.ObserveAck(Ack, Now, WorldObjects);
		}
	}
	NameQuery.Tick(Now);
	if (Frame != nullptr && NameQuery.Num() > 0 && Now - LastPruneSeconds >= PruneIntervalSeconds)
	{
		LastPruneSeconds = Now;
		const uint32 Count = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
		TSet<uint32> Present;
		Present.Reserve(Count);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			Present.Add(Frame->objects[Index].object_id);
		}
		// The selection's stack, a quantity prompt's (#2301) and a hovered slot's (#5403) keep their names though the
		// frame does not list a held or contained item.
		const uint32 Kept = KeptSelectionIid;
		const uint32 Wanted = WantedStackIid;
		const uint32 Hovered = HoveredStackIid;
		NameQuery.PruneToFrame([&Present, Kept, Wanted, Hovered](uint32 Iid)
		{
			return Iid == Kept || Iid == Wanted || Iid == Hovered || Present.Contains(Iid);
		}, Now);
	}
	if (NeededIid != 0u && NameQuery.ShouldRequest(NeededIid, Now))
	{
		if (NativeLobby != nullptr)
		{
			FAcWorldNameAckState Ack;
			if (!NativeLobby->QueryNativeWorldName(NeededIid, Ack))
			{
				Ack.Iid = NeededIid;
				Ack.Result = AC_WORLD_NAME_UNKNOWN; // not in the native world yet: asked again at the retry
			}
			NativeNameSeq = NativeNameSeq + 1u ? NativeNameSeq + 1u : 1u;
			Ack.RequestSeq = NativeNameSeq;
			Ack.BridgeEpoch = BridgeEpoch;
			NameQuery.NoteRequested(NeededIid, NativeNameSeq, Now);
			NameQuery.ObserveAck(Ack, Now);
		}
		else if (const uint32 Seq = Writer->RequestWorldName(NeededIid); Seq != 0u)
		{
			NameQuery.NoteRequested(NeededIid, Seq, Now);
		}
	}
}

void UAcWorldTooltipDomain::EnsureWidget()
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
	Widget = CreateWidget<UAcWorldTooltipWidget>(World, UAcWorldTooltipWidget::StaticClass());
	if (Widget != nullptr)
	{
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcWorldTooltipDomain::HideWidget()
{
	if (Widget != nullptr)
	{
		Widget->Hide();
	}
}

void UAcWorldTooltipDomain::TeardownWidget()
{
	if (Widget != nullptr)
	{
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
}
