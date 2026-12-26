#include "AcRetailOptionsCharacter.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativePlayerState.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPlayerOptionCatalog.h"
#include "AcServerFeatures.h"
#include "AcSettingsDomain.h"
#include "AcSettingsModel.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarSettingsSubsystem.h"

static constexpr uint32 CharacterOptionStrings = 0x23000003;
static constexpr uint32 CharacterApply = 0x100001FC;
static constexpr uint32 CharacterReset = 0x100001FD;
static constexpr uint32 CharacterDefaults = 0x100001FE;
// Restores sent on their own before the page gives up and leaves Reset to the player.
static constexpr int32 MaxRevertAttempts = 3;

namespace
{
	struct FCharacterOptionRow
	{
		uint32 Option = 0;
		uint32 Label = 0;
		uint32 Tooltip = 0;
	};
}

static constexpr uint32 Heading = MAX_uint32;
static constexpr uint32 Separator = MAX_uint32 - 1;

// Installed table indices in Character page order, observed in PlayerOptionPage registration.
static constexpr FCharacterOptionRow CharacterOptionRows[] = {
	{Heading, 0x06489B6E},
	{ 7, 0x06392C64, 0x07007AF0},
	{34, 0x07BD8145, 0x04E83420},
	{41, 0x0C9C8D44, 0x046A24E0},
	{Separator},
	{Heading, 0x0A9BC99E},
	{14, 0x08EFDC52, 0x060D17F0},
	{ 8, 0x01AA38B3, 0x0BA949B0},
	{20, 0x0CA45A52, 0x05C9AF90},
	{AcPlayerOptionCatalog::SideBySideVitalsOptionId, 0x075BF2D3, 0x0E065510},
	{21, 0x038EDFBE, 0x0C1B07C0},
	{ 4, 0x0A27C513, 0x01319860},
	{48, 0x07D4E657, 0x05CEA650},
	{ 5, 0x026973A9, 0x0AD57D00},
	{22, 0x0F73E823, 0x0284D6B0},
	{26, 0x0AFFDB97, 0x097C1780},
	{45, 0x0319B435, 0x03A27170},
	{33, 0x0914C873, 0x0722A8B0},
	{44, 0x0E906265, 0x065AEE10},
	{47, 0x098FFFED, 0x0FCB15C0},
	{50, 0x08F989EB, 0x0F9C74A0},
	{Separator},
	{Heading, 0x0CBAAFAE},
	{ 1, 0x0820C973, 0x0711E8A0},
	{ 2, 0x097C6EC3, 0x0C242ED0},
	{24, 0x0EB7DF13, 0x017897C0},
	{15, 0x0E2897F0, 0x0FC16340},
	{17, 0x08951C44, 0x042ABBF0},
	{18, 0x06E70193, 0x09FD9C20},
	{Separator},
	{Heading, 0x0872DFFE},
	{16, 0x007A91A3, 0x0A944320},
	{ 9, 0x0C58D2FE, 0x01066700},
	{ 6, 0x0D2B0395, 0x09815C00},
	{ 3, 0x0DC749B3, 0x0B6FA0A0},
	{23, 0x03E4D135, 0x03ADA720},
	{28, 0x0E75C018, 0x0144B830},
	{29, 0x033BD195, 0x09A05720},
	{30, 0x0F9359EB, 0x000ADF90},
	{31, 0x097EB37C, 0x08940100},
	{32, 0x08EB8183, 0x081D5420},
	{40, 0x0FA095E3, 0x0E89E360},
	{Separator},
	{Heading, 0x08674D5E},
	{10, 0x03A3C98E, 0x0919D8A0},
	{12, 0x02631C59, 0x05D5DBF0},
	{13, 0x00BA5794, 0x09A84F40},
	{ 0, 0x0815164B, 0x0592BB50},
	{25, 0x0E5476BB, 0x0CF6AD50},
	{42, 0x095CA323, 0x02262200},
	{43, 0x07201013, 0x0201EB30},
	{Separator},
	{Heading, 0x0987FE8E},
	{11, 0x02E2D2C5, 0x0C9DC710},
	{27, 0x050F2394, 0x09D31A00},
	{35, 0x0E6C3194, 0x09852920},
	{36, 0x0C7FA424, 0x02641270},
	{37, 0x018048B4, 0x0B9BF0B0},
	{38, 0x01250F94, 0x0991BCC0},
	{46, 0x0A84ECA4, 0x0A4BA6F0},
	{52, 0x0D16E9A3, 0x0A6286A0},
	{Separator},
};

TArray<uint32> AcOptionsCharacter::GetCheckBoxOptions()
{
	TArray<uint32> Options;
	for (const FCharacterOptionRow& Entry : CharacterOptionRows)
	{
		if (Entry.Option != Heading && Entry.Option != Separator)
		{
			Options.Add(Entry.Option);
		}
	}
	return Options;
}

void FAcRetailOptionsCharacter::Tick(UAcBridgeSubsystem& Subsystem)
{
	if (const uint64 Hidden = AcServerFeatures::GetUnsupportedPlayerOptions(&Subsystem); Hidden != HiddenOptions)
	{
		HiddenOptions = Hidden;
		Rows->Reset();
		bRowsBuilt = false;
	}
	UWorld* World = Subsystem.GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	UAcSettingsModel* PlayerSettings = Settings ? Settings->GetSettingsModel() : nullptr;
	if (!PlayerSettings || !PlayerSettings->IsGameplayAvailable())
	{
		ClearSession();
		return;
	}
	const uint32 CurrentPlayerId = PlayerSettings->GetGameplayPlayerIid();
	const uint32 CurrentPlayerEpoch = PlayerSettings->GetGameplayPlayerEpoch();
	const uint32 CurrentBridgeEpoch = PlayerSettings->GetGameplayBridgeEpoch();
	if (Model.Get() != PlayerSettings || PlayerId != CurrentPlayerId ||
		PlayerEpoch != CurrentPlayerEpoch || BridgeEpoch != CurrentBridgeEpoch)
	{
		ClearSession();
		PlayerId = CurrentPlayerId;
		PlayerEpoch = CurrentPlayerEpoch;
		BridgeEpoch = CurrentBridgeEpoch;
	}
	FAcRetailCharacterOptionsStore NextStore;
	if (UAcSettingsDomain* SettingsDomain = Subsystem.GetDomain<UAcSettingsDomain>())
	{
		const TWeakObjectPtr<UAcSettingsDomain> Authority(SettingsDomain);
		NextStore.Read = [Authority](uint32 Option, bool& bOutNativeValue)
		{
			return Authority.IsValid() && Authority->ReadPlayerOption(Option, bOutNativeValue);
		};
		const UAcLobbyDomain* Lobby = Subsystem.GetDomain<UAcLobbyDomain>();
		if (Lobby && Lobby->IsNativeBackend())
		{
			// The native session keeps the edits a preview until Apply; Reset drops them.
			NextStore.Preview = [Authority](TConstArrayView<TPair<FName, bool>> Edits)
			{
				return Authority.IsValid() && Authority->RequestNativeGameplayOptions(EAcNativeOptionPreview::Update, Edits);
			};
			NextStore.Apply = [Authority]()
			{
				return Authority.IsValid() && Authority->RequestNativeGameplayOptions(EAcNativeOptionPreview::Apply);
			};
			NextStore.Revert = [Authority](TConstArrayView<TPair<FName, bool>>)
			{
				return Authority.IsValid() && Authority->RequestNativeGameplayOptions(EAcNativeOptionPreview::Reset);
			};
		}
		else
		{
			// The retail client takes and keeps each change at once (the bridge's option mailbox), so Apply has nothing
			// left to do and Reset writes the earlier values back.
			const auto Write = [Authority](TConstArrayView<TPair<FName, bool>> Edits)
			{
				return Authority.IsValid() && Authority->RequestGameplayOptions(Edits);
			};
			NextStore.Preview = Write;
			NextStore.Apply = []() { return true; };
			const TWeakObjectPtr<UAcSettingsModel> OptionsModel(PlayerSettings);
			NextStore.Revert = [Write, OptionsModel](TConstArrayView<TPair<FName, bool>> Edits)
			{
				TArray<TPair<FName, bool>> Changed;
				for (const TPair<FName, bool>& Edit : Edits)
				{
					bool bCurrent = false;
					if (!OptionsModel.IsValid() || !OptionsModel->GetGameplayCommittedValue(Edit.Key, bCurrent) || bCurrent != Edit.Value)
					{
						Changed.Add(Edit);
					}
				}
				// The write lands later: the earlier values stay saved until the model shows them (Observe), so a restore
				// that fails is sent again.
				if (!Changed.IsEmpty())
				{
					Write(Changed);
				}
				return Changed.IsEmpty();
			};
		}
	}
	Observe(*PlayerSettings, MoveTemp(NextStore));
}

void FAcRetailOptionsCharacter::Observe(UAcSettingsModel& PlayerSettings, FAcRetailCharacterOptionsStore InStore)
{
	Model = &PlayerSettings;
	Store = MoveTemp(InStore);
	if (CanEdit())
	{
		for (TMap<FName, bool>::TIterator Saved = SavedValues.CreateIterator(); Saved; ++Saved)
		{
			bool bCurrent = false;
			if (PlayerSettings.GetGameplayCommittedValue(Saved.Key(), bCurrent) && bCurrent == Saved.Value())
			{
				Saved.RemoveCurrent();
			}
		}
		if (SavedValues.IsEmpty())
		{
			RevertAttempts = 0;
		}
		if (bRevertPending)
		{
			Revert();
		}
	}
}

void FAcRetailOptionsCharacter::BuildRows(const IAcOriginalViewRetailWindow& Window)
{
	for (const FCharacterOptionRow& Entry : CharacterOptionRows)
	{
		if (Entry.Option < 64u && (HiddenOptions & (uint64{1} << Entry.Option)) != 0u)
		{
			continue;
		}
		if (Entry.Option == Separator)
		{
			Rows->AddSeparator();
			continue;
		}
		const FText Label = FText::FromString(Window.ResolveTableText(CharacterOptionStrings, Entry.Label));
		if (Entry.Option == Heading)
		{
			Rows->AddHeader(Label);
			continue;
		}
		const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::FindNative(Entry.Option);
		const FText Tooltip = FText::FromString(Window.ResolveTableText(CharacterOptionStrings, Entry.Tooltip));
		if (Definition)
		{
			const FName Id = Definition->Id;
			Rows->AddCheckBox(Id, {Label, Tooltip, false}, false,
				[this, Id](bool bChecked) { SetOption(Id, bChecked); });
		}
		else
		{
			Rows->AddCheckBox(NAME_None, {Label, Tooltip, false}, false, {});
		}
	}
	bRowsBuilt = true;
}

void FAcRetailOptionsCharacter::Sync(IAcOriginalViewRetailWindow& Window)
{
	if (!bRowsBuilt)
	{
		BuildRows(Window);
	}
	const UAcSettingsModel* PlayerSettings = Model.Get();
	const bool bEditable = CanEdit() && !bRevertPending;
	for (const FCharacterOptionRow& Entry : CharacterOptionRows)
	{
		if (const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::FindNative(Entry.Option))
		{
			// #7118: a row shows its option's state whenever the state is known, and is ghosted only when it is not
			// (retail's ghosted check box has one image for both states). An option this client cannot write, or one
			// waiting on an apply, shows its state and takes no click.
			bool bValue = false;
			bool bNativeValue = false;
			const bool bHeld = PlayerSettings && PlayerSettings->GetGameplayCommittedValue(Definition->Id, bValue);
			if (bHeld)
			{
				bNativeValue = AcPlayerOptionCatalog::ToNativeValue(*Definition, bValue);
			}
			const bool bKnown = bHeld || (Store.Read && Store.Read(Entry.Option, bNativeValue));
			Rows->SetEnabled(Definition->Id, bKnown);
			Rows->SetReadOnly(Definition->Id, !bHeld || !bEditable);
			Rows->SetChecked(Definition->Id, bKnown && bNativeValue);
		}
	}
	Rows->Present(Window, AcOptionsCharacter::List);
	const bool bHasChanges = !SavedValues.IsEmpty();
	Window.SetChildGhosted(AcOptionsCharacter::Page, CharacterApply, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsCharacter::Page, CharacterReset, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsCharacter::Page, CharacterDefaults, !bEditable);
}

bool FAcRetailOptionsCharacter::CanEdit() const
{
	const UAcSettingsModel* PlayerSettings = Model.Get();
	return Store.Preview && Store.Apply && Store.Revert && PlayerSettings && !PlayerSettings->IsGameplayApplyPending();
}

void FAcRetailOptionsCharacter::SetOption(FName Id, bool bNativeValue)
{
	const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(Id);
	if (Definition)
	{
		const TPair<FName, bool> Edit(Id, AcPlayerOptionCatalog::ToPlayerValue(*Definition, bNativeValue));
		Preview(MakeArrayView(&Edit, 1));
	}
}

void FAcRetailOptionsCharacter::Preview(TConstArrayView<TPair<FName, bool>> Edits)
{
	if (!CanEdit() || bRevertPending || Edits.IsEmpty())
	{
		return;
	}
	const UAcSettingsModel& PlayerSettings = *Model.Get();
	TMap<FName, bool> Previous;
	// The setter can also change a coupled fellowship option. Compare the observed before/after values.
	for (const FAcPlayerOptionDefinition& Definition : AcPlayerOptionCatalog::Entries())
	{
		bool bCurrent = false;
		if (!SavedValues.Contains(Definition.Id) && PlayerSettings.GetGameplayCommittedValue(Definition.Id, bCurrent))
		{
			Previous.Add(Definition.Id, bCurrent);
		}
	}
	if (Store.Preview(Edits))
	{
		for (const TPair<FName, bool>& Entry : Previous)
		{
			SavedValues.Add(Entry.Key, Entry.Value);
		}
	}
}

void FAcRetailOptionsCharacter::HandleButton(uint32 ElementId)
{
	if (!CanEdit() || bRevertPending)
	{
		return;
	}
	switch (ElementId)
	{
	case CharacterApply:
		if (!SavedValues.IsEmpty() && Store.Apply())
		{
			SavedValues.Reset();
		}
		break;
	case CharacterReset:
		RevertAttempts = 0;
		Revert();
		break;
	case CharacterDefaults:
	{
		const UAcSettingsModel& PlayerSettings = *Model.Get();
		TArray<TPair<FName, bool>> Edits;
		for (const FCharacterOptionRow& Entry : CharacterOptionRows)
		{
			if (const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::FindNative(Entry.Option))
			{
				bool bCurrent = false;
				bool bDefault = false;
				if (PlayerSettings.GetGameplayCommittedValue(Definition->Id, bCurrent) &&
					PlayerSettings.GetGameplayDefaultValue(Definition->Id, bDefault) && bCurrent != bDefault)
				{
					Edits.Emplace(Definition->Id, bDefault);
				}
			}
		}
		Preview(Edits);
		break;
	}
	default:
		break;
	}
}

void FAcRetailOptionsCharacter::Revert()
{
	bRevertPending = !SavedValues.IsEmpty();
	if (!bRevertPending || !CanEdit())
	{
		return;
	}
	if (RevertAttempts >= MaxRevertAttempts)
	{
		// The values stay saved and Reset stays available, but nothing more is sent until the player asks.
		bRevertPending = false;
		return;
	}
	++RevertAttempts;
	TArray<TPair<FName, bool>> Restore;
	for (const TPair<FName, bool>& Saved : SavedValues)
	{
		Restore.Emplace(Saved.Key, Saved.Value);
	}
	if (Store.Revert(Restore))
	{
		SavedValues.Reset();
		bRevertPending = false;
		RevertAttempts = 0;
	}
}

void FAcRetailOptionsCharacter::Leave()
{
	Rows->CloseMenu();
	Rows->EndSlider(true);
	RevertAttempts = 0;
	Revert();
}

void FAcRetailOptionsCharacter::ReleaseRows()
{
	Rows->Reset();
	bRowsBuilt = false;
}

void FAcRetailOptionsCharacter::ClearSession()
{
	SavedValues.Reset();
	Store = {};
	Model.Reset();
	PlayerId = 0;
	PlayerEpoch = 0;
	BridgeEpoch = 0;
	bRevertPending = false;
	RevertAttempts = 0;
}
