#include "AcRetailCharacterPages.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcMessageShadowDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailCharacterText.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcServerFeatures.h"
#include "AcTitleModel.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "ac_bridge_protocol.h"

namespace AcRetailCharacter
{
	constexpr uint32 InformationLayout = 0x2100001A;
	constexpr uint32 InformationRoot = 0x1000011B;
	constexpr uint32 InformationText = 0x1000011D;
	constexpr uint32 InformationClose = 0x100000FC;
	constexpr uint32 StatsLayout = 0x2100002E;
	constexpr uint32 StatsRoot = 0x10000227;
	constexpr uint32 StatsClose = 0x1000022A;
	constexpr uint32 StatRowsLayout = 0x21000045;
	constexpr uint32 StatList = 0x1000023D;
	constexpr uint32 StatRow = 0x10000248;
	constexpr uint32 StatIcon = 0x10000129;
	constexpr uint32 StatName = 0x1000012A;
	constexpr uint32 StatValue = 0x1000012B;
	constexpr uint32 TitlesLayout = 0x2100005E;
	constexpr uint32 TitlesList = 0x10000532;
	constexpr uint32 TitleRow = 0x10000536;
	constexpr uint32 TitleLabel = 0x10000537;
	constexpr uint32 CurrentTitle = 0x1000052F;
	constexpr uint32 SetTitle = 0x10000535;
	constexpr uint32 RaiseOne = 0x10000246;
	constexpr uint32 RaiseTen = 0x100005EB;
	constexpr uint32 IdleFooter = 0x10000240;

	struct FTab
	{
		EAcCharacterSheetTab Tab;
		uint32 Button;
		uint32 Content;
	};

	constexpr FTab Tabs[] = {
		{EAcCharacterSheetTab::Attributes, 0x10000228, 0x1000022B},
		{EAcCharacterSheetTab::Skills, 0x10000229, 0x1000022C},
		{EAcCharacterSheetTab::Titles, 0x10000538, 0x10000539},
	};

	static FAcRetailListRow MakeStatRow(const FString& Name, const FString& Value, TOptional<uint32> Color,
		uint32 Icon, bool bSelected)
	{
		FAcRetailListRow Row;
		Row.TemplateKey = StatRow;
		Row.State = bSelected ? 6u : 1u;
		Row.Fields.Add({StatName, Name, {}, {}});
		Row.Fields.Add({StatValue, Value, Color, {}});
		if (Icon)
		{
			Row.Fields.Add({StatIcon, {}, {}, Icon});
		}
		return Row;
	}
}

void UAcRetailCharacterPages::Initialize(UAcCharacterDomain& InOwner)
{
	Owner = &InOwner;
}

bool UAcRetailCharacterPages::IsHosting() const
{
	const UAcLegacyViewDomain* Legacy = Owner->Subsystem->GetDomain<UAcLegacyViewDomain>();
	return Legacy && Legacy->IsRetailUiHosted();
}

bool UAcRetailCharacterPages::IsOpen() const
{
	return bInformationOpen || bStatsOpen;
}

int32 UAcRetailCharacterPages::GetTab() const
{
	return static_cast<int32>(bInformationOpen ? EAcCharacterSheetTab::Summary : StatsTab);
}

bool UAcRetailCharacterPages::IsTitlesOffered() const
{
	return AcServerFeatures::IsSupported(Owner->Subsystem, AcCore::EServerFeature::Titles);
}

bool UAcRetailCharacterPages::Open(EAcCharacterSheetTab Tab)
{
	const bool bInformation = Tab == EAcCharacterSheetTab::Summary;
	if (Tab == EAcCharacterSheetTab::Titles && !IsTitlesOffered())
	{
		Tab = EAcCharacterSheetTab::Attributes;
	}
	if (!bInformation && Tab != EAcCharacterSheetTab::Attributes && Tab != EAcCharacterSheetTab::Skills &&
		Tab != EAcCharacterSheetTab::Titles)
	{
		return false;
	}
	if (!EnsureSurface(bInformation))
	{
		return false;
	}
	if (bInformation)
	{
		bInformationOpen = true;
	}
	else
	{
		StatsTab = Tab;
		bStatsOpen = true;
	}
	HostPage(bInformation);
	return bInformation ? bInformationOpen : bStatsOpen;
}

void UAcRetailCharacterPages::ToggleStats()
{
	if (bStatsOpen)
	{
		ClosePage(false);
	}
	else
	{
		Open(StatsTab);
	}
}

void UAcRetailCharacterPages::Close()
{
	ClosePage(bInformationOpen);
}

void UAcRetailCharacterPages::ClosePage(bool bInformation)
{
	bool& bOpen = bInformation ? bInformationOpen : bStatsOpen;
	if (!bInformation && bOpen && TrainDialog && TrainDialog->IsShowingDialog())
	{
		Owner->CancelTrainProposal(FString(), false);
	}
	bOpen = false;
	if (UAcRetailWindowSurface* Surface = bInformation ? InformationSurface.Get() : StatsSurface.Get())
	{
		Surface->SetVisibility(ESlateVisibility::Collapsed);
		if (Host)
		{
			Host->ReleasePanelPage(*Surface);
		}
	}
}

void UAcRetailCharacterPages::Reset()
{
	if (TrainDialog && TrainDialog->IsShowingDialog())
	{
		Owner->CancelTrainProposal(FString(), false);
	}
	TrainDialog = nullptr;
	if (Host)
	{
		if (InformationSurface)
		{
			Host->ReleaseWindow(*InformationSurface);
		}
		if (StatsSurface)
		{
			Host->ReleaseWindow(*StatsSurface);
		}
	}
	Host = nullptr;
	InformationSurface = nullptr;
	StatsSurface = nullptr;
	InformationWindow.Reset();
	StatsWindows.Reset();
	Appearance.Reset();
	InformationLines.Reset();
	StatRows.Reset();
	TitleRows.Reset();
	SelectedStat = {};
	SelectedTitle = INDEX_NONE;
	bInformationOpen = false;
	bStatsOpen = false;
	StatsTab = EAcCharacterSheetTab::Attributes;
}

bool UAcRetailCharacterPages::EnsureSurface(bool bInformation)
{
	const UAcLegacyViewDomain* Legacy = Owner->Subsystem->GetDomain<UAcLegacyViewDomain>();
	if (!Legacy || !Legacy->IsRetailUiHosted())
	{
		return false;
	}
	TSharedPtr<const IAcOriginalViewUiAppearance> Current = Legacy->GetNativeUiPreviewAppearance();
	if (Appearance != Current)
	{
		Reset();
		Appearance = MoveTemp(Current);
	}
	Host = Owner->Subsystem->GetDomain<UAcRetailUiDomain>();
	UWorld* World = Owner->Subsystem->GetWorld();
	if (!Host || !World || !Appearance)
	{
		return false;
	}
	TObjectPtr<UAcRetailWindowSurface>& Surface = bInformation ? InformationSurface : StatsSurface;
	if (!Surface)
	{
		Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
		if (!Surface)
		{
			return false;
		}
		const TWeakObjectPtr<UAcRetailCharacterPages> Weak(this);
		Surface->OnButtonClicked = [Weak](uint32 Id)
		{
			if (UAcRetailCharacterPages* Pages = Weak.Get())
			{
				Pages->HandleButton(Id);
			}
		};
		Surface->OnSlotPressed = [Weak](uint32 List, int32 Index)
		{
			if (UAcRetailCharacterPages* Pages = Weak.Get())
			{
				Pages->SelectRow(List, Index);
			}
		};
	}
	return true;
}

TSharedPtr<IAcOriginalViewRetailWindow> UAcRetailCharacterPages::GetStatsWindow()
{
	using namespace AcRetailCharacter;
	if (!Appearance)
	{
		return nullptr;
	}
	TSharedPtr<IAcOriginalViewRetailWindow>& Window = StatsWindows.FindOrAdd(StatsTab);
	if (!Window)
	{
		TArray<uint32, TInlineAllocator<2>> HiddenContents;
		for (const FTab& Tab : Tabs)
		{
			if (Tab.Tab != StatsTab)
			{
				HiddenContents.Add(Tab.Content);
			}
		}
		Window = Appearance->CreateRetailWindowTab(StatsLayout, StatsRoot, HiddenContents);
		if (Window)
		{
			Window->SetTableText(0x1000023A, TextTable, 0x0376536C);
			for (const FTab& Tab : Tabs)
			{
				Window->RegisterTabButton(Tab.Button);
				Window->SetState(Tab.Button, Tab.Tab == StatsTab ? 0x0Cu : 0x0Bu);
			}
		}
	}
	return Window;
}

void UAcRetailCharacterPages::HostPage(bool bInformation)
{
	using namespace AcRetailCharacter;
	if (bInformation)
	{
		if (!InformationWindow)
		{
			InformationWindow = Appearance->CreateRetailWindow(InformationLayout, InformationRoot);
		}
		if (!InformationWindow)
		{
			ClosePage(true);
			return;
		}
		UpdateInformation(*InformationWindow);
		InformationSurface->Bind(InformationWindow);
		InformationSurface->SetVisibility(ESlateVisibility::Visible);
		const TWeakObjectPtr<UAcRetailCharacterPages> Weak(this);
		Host->HostPanelPage(*InformationSurface, InformationWindow, {[Weak]()
		{
			if (UAcRetailCharacterPages* Pages = Weak.Get())
			{
				Pages->ClosePage(true);
			}
		}, {}, true});
		InformationSurface->Present();
		return;
	}
	if (bStatsOpen)
	{
		if (StatsTab == EAcCharacterSheetTab::Titles && !IsTitlesOffered())
		{
			StatsTab = EAcCharacterSheetTab::Attributes;
		}
		const TSharedPtr<IAcOriginalViewRetailWindow> Window = GetStatsWindow();
		if (!Window)
		{
			ClosePage(false);
			return;
		}
		for (const FTab& Tab : Tabs)
		{
			Window->SetVisible(Tab.Button, Tab.Tab != EAcCharacterSheetTab::Titles || IsTitlesOffered());
		}
		if (StatsTab == EAcCharacterSheetTab::Titles)
		{
			UpdateTitles(*Window);
		}
		else
		{
			UpdateStats(*Window);
		}
		StatsSurface->Bind(Window);
		StatsSurface->SetVisibility(ESlateVisibility::Visible);
		const TWeakObjectPtr<UAcRetailCharacterPages> Weak(this);
		Host->HostPanelPage(*StatsSurface, Window, {[Weak]()
		{
			if (UAcRetailCharacterPages* Pages = Weak.Get())
			{
				Pages->ClosePage(false);
			}
		}, [Weak]()
		{
			if (UAcRetailCharacterPages* Pages = Weak.Get())
			{
				Pages->Open(Pages->StatsTab);
			}
		}, false});
		StatsSurface->Present();
	}
}

void UAcRetailCharacterPages::Tick(bool bInWorld)
{
	if (!bInWorld || !IsHosting())
	{
		if (Appearance)
		{
			Reset();
		}
		return;
	}
	if (IsOpen())
	{
		if (EnsureSurface(bInformationOpen) && IsOpen())
		{
			HostPage(bInformationOpen);
		}
	}
}

void UAcRetailCharacterPages::HandleButton(uint32 ElementId)
{
	using namespace AcRetailCharacter;
	if (!bInformationOpen)
	{
		for (const FTab& Tab : Tabs)
		{
			if (ElementId == Tab.Button)
			{
				Open(Tab.Tab);
				return;
			}
		}
	}
	if (ElementId == InformationClose || ElementId == StatsClose)
	{
		Close();
	}
	else if (ElementId == SetTitle && SelectedTitle != INDEX_NONE)
	{
		if (UAcTitleModel* Titles = Owner->GetTitleModel())
		{
			Titles->SelectTitle(SelectedTitle);
		}
	}
	else if (ElementId == RaiseOne || ElementId == RaiseTen)
	{
		FAcCharacterSkillValue Skill;
		if (SelectedStat.Target == EAcCharacterAdvancementTarget::Skill &&
			Owner->GetModel()->FindSkill(SelectedStat.Id, Skill) &&
			Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained)
		{
			Owner->RequestTrain(SelectedStat.Id);
		}
		else
		{
			Owner->RequestRaise(SelectedStat.Target, SelectedStat.Id, ElementId == RaiseTen);
		}
	}
}

bool UAcRetailCharacterPages::ShowTrainConfirmation(const FString& Skill, int32 Cost, int32 Remaining)
{
	if (!bStatsOpen || StatsTab != EAcCharacterSheetTab::Skills || !Host || !Appearance)
	{
		return false;
	}
	if (!TrainDialog)
	{
		TrainDialog = CreateWidget<UAcRetailDialogSurface>(Owner->Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
	}
	if (!TrainDialog)
	{
		return false;
	}
	const TWeakObjectPtr<UAcRetailCharacterPages> Weak(this);
	TrainDialog->OnClicked = [Weak](uint32 Element)
	{
		if (UAcRetailCharacterPages* Pages = Weak.Get())
		{
			Pages->AnswerTrainConfirmation(Element == 0x17u);
		}
	};
	const FString Text = FString::Printf(TEXT("Train %s for %d skill credits? You will have %d skill credits left."),
		*Skill, Cost, Remaining);
	return TrainDialog->ShowDialog(*Host, *Appearance, 0x15u, Text);
}

void UAcRetailCharacterPages::HideTrainConfirmation()
{
	if (TrainDialog)
	{
		TrainDialog->HideDialog();
	}
}

bool UAcRetailCharacterPages::AnswerTrainConfirmation(bool bConfirm)
{
	if (!TrainDialog || !TrainDialog->IsShowingDialog())
	{
		return false;
	}
	if (bConfirm)
	{
		return Owner->ConfirmTrainProposal();
	}
	Owner->CancelTrainProposal(FString(), false);
	return true;
}

void UAcRetailCharacterPages::SelectRow(uint32 ListId, int32 Index)
{
	if (ListId == AcRetailCharacter::StatList && StatRows.IsValidIndex(Index) && StatRows[Index].Id)
	{
		SelectedStat = StatRows[Index];
	}
	else if (ListId == AcRetailCharacter::TitlesList && TitleRows.IsValidIndex(Index))
	{
		SelectedTitle = TitleRows[Index];
	}
}

void UAcRetailCharacterPages::UpdateInformation(IAcOriginalViewRetailWindow& Window)
{
	TArray<FString> Lines;
	if (const AcCore::FPlayerDescriptionQualities* Qualities = FindQualities())
	{
		const UAcUiInventoryModel* Inventory = Owner->Subsystem->GetInventoryModel();
		Lines = AcRetailCharacter::BuildInformation(*Qualities, *Appearance,
			Inventory ? Inventory->GetCurrentBurden() : 0, Inventory ? Inventory->GetMaximumBurden() : 0,
			AcServerFeatures::GetRules(Owner->Subsystem));
	}
	if (Lines != InformationLines)
	{
		InformationLines = MoveTemp(Lines);
		Window.SetTextDocument(AcRetailCharacter::InformationText, InformationLines);
	}
}

const AcCore::FPlayerDescriptionQualities* UAcRetailCharacterPages::FindQualities() const
{
	const UAcMessageShadowDomain* Domain = Owner->Subsystem->GetDomain<UAcMessageShadowDomain>();
	return Domain ? Domain->FindPlayerQualities(Owner->PresentedPlayerIid) : nullptr;
}

void UAcRetailCharacterPages::UpdateStats(IAcOriginalViewRetailWindow& Window)
{
	using namespace AcRetailCharacter;
	const UAcCharacterModel& Model = *Owner->GetModel();
	const UAcUiWindowManager* WindowManager = Owner->Subsystem->GetDomain<UAcUiWindowManager>();
	const FString Name = WindowManager ? WindowManager->GetLayoutProfiles().GetCharacterName() : FString();
	const AcCore::FPlayerDescriptionQualities* Qualities = FindQualities();
	UpdateIdentityHeader(Window, *Appearance, Name, Qualities);
	const TArray<int64> Thresholds = Model.GetLevelThresholds();
	UpdateExperienceHeader(Window, *Appearance, Model.GetLevel(), Model.GetTotalXp(), Thresholds, Qualities);
	TArray<FAcRetailListRow> Rows;
	StatRows.Reset();
	if (StatsTab == EAcCharacterSheetTab::Attributes)
	{
		constexpr int32 Primaries[] = {1, 2, 4, 3, 5, 6};
		constexpr int32 Vitals[] = {1, 3, 5};
		const auto AddAttribute = [&](const FAcCharacterStatValue& Stat, EAcCharacterAdvancementTarget Target)
		{
			const bool bVital = Target == EAcCharacterAdvancementTarget::Vital;
			const FString Value = bVital
				? FString::Printf(TEXT("%d/%d"), Stat.CurrentValue, Stat.EffectiveValue)
				: FString::FromInt(Stat.EffectiveValue);
			const FRowTarget Row{Target, Stat.Id};
			StatRows.Add(Row);
			const TOptional<uint32> Color = bVital ? TOptional<uint32>() : StatValueColor(Stat.EffectiveValue, Stat.BaseValue);
			Rows.Add(MakeStatRow(Stat.Name, Value, Color, Appearance->FindRetailAttributeIcon(Stat.Id, bVital), Row == SelectedStat));
		};
		for (const int32 Id : Primaries)
		{
			FAcCharacterStatValue Stat;
			if (Model.FindPrimary(Id, Stat))
			{
				AddAttribute(Stat, EAcCharacterAdvancementTarget::Primary);
			}
		}
		for (const int32 Id : Vitals)
		{
			FAcCharacterStatValue Stat;
			if (Model.FindVital(Id, Stat))
			{
				AddAttribute(Stat, EAcCharacterAdvancementTarget::Vital);
			}
		}
	}
	else
	{
		UAcMessageShadowDomain* Shadow = Owner->Subsystem->GetDomain<UAcMessageShadowDomain>();
		const float VitaeMultiplier = Model.GetVitae().Multiplier;
		TArray<FAcCharacterSkillValue> Skills = Model.GetSkills();
		Skills.RemoveAll([](const FAcCharacterSkillValue& Skill)
		{
			return (Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0u;
		});
		Skills.Sort([](const FAcCharacterSkillValue& Left, const FAcCharacterSkillValue& Right)
		{
			return Left.GetListedClass() != Right.GetListedClass() ? Left.GetListedClass() > Right.GetListedClass()
				: Left.Name.Compare(Right.Name) < 0;
		});
		int32 SkillIndex = 0;
		// Retail keeps all four headings in the scrollable list, even when a section is empty.
		for (int32 Section = static_cast<int32>(EAcCharacterAdvancementClass::Specialized);
			Section >= static_cast<int32>(EAcCharacterAdvancementClass::Unavailable); --Section)
		{
			Rows.Add({0x1000024Cu - static_cast<uint32>(Section), {}, {}});
			StatRows.Add({});
			while (Skills.IsValidIndex(SkillIndex) && static_cast<int32>(Skills[SkillIndex].GetListedClass()) == Section)
			{
				const FAcCharacterSkillValue& Skill = Skills[SkillIndex++];
				const FRowTarget Row{EAcCharacterAdvancementTarget::Skill, Skill.Id};
				StatRows.Add(Row);
				const TOptional<uint32> Raw = Shadow ? Shadow->ReadRawCharacterSkill(Owner->PresentedPlayerIid, Skill.Id)
					: TOptional<uint32>();
				const TOptional<uint32> Color = Raw
					? StatValueColor(Skill.EffectiveValue, static_cast<int32>(FMath::Min(*Raw, static_cast<uint32>(MAX_int32))),
						VitaeMultiplier)
					: TOptional<uint32>();
				Rows.Add(MakeStatRow(Skill.Name, FString::FromInt(Skill.EffectiveValue),
					Color, Appearance->FindRetailSkillIcon(Skill.Id), Row == SelectedStat));
			}
		}
	}
	Window.SetLayoutList(StatList, StatRowsLayout, Rows, INDEX_NONE);
	UpdateAdvancement(Window);
}

void UAcRetailCharacterPages::UpdateAdvancement(IAcOriginalViewRetailWindow& Window)
{
	using namespace AcRetailCharacter;
	const UAcCharacterModel& Model = *Owner->GetModel();
	const bool bHasSelection = StatRows.Contains(SelectedStat) && SelectedStat.Id != 0;
	FAcCharacterSkillValue Skill;
	const bool bTrain = bHasSelection && SelectedStat.Target == EAcCharacterAdvancementTarget::Skill &&
		Model.FindSkill(SelectedStat.Id, Skill) && Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained;
	const uint32 Footer = SelectAdvancementFooter(Window, bHasSelection,
		SelectedStat.Target == EAcCharacterAdvancementTarget::Skill && !bTrain);
	const auto Label = [&](const char* Key) { return Appearance->FormatRetailText(TextTable, Key, {}); };
	if (Footer == IdleFooter)
	{
		Window.SetChildText(Footer, 0x10000242, Label("ID_StatManagement_Footer_SkillCreditsLabel"));
		Window.SetChildText(Footer, 0x10000243, FString::FromInt(Model.GetAvailableSkillCredits()));
		Window.SetChildText(Footer, 0x10000244, Label("ID_StatManagement_Footer_ExperienceLabel"));
		Window.SetChildText(Footer, 0x10000245, FText::AsNumber(Model.GetAvailableXp()).ToString());
		Window.SetChildText(Footer, 0x1000024E, Label(StatsTab == EAcCharacterSheetTab::Attributes
			? "ID_StatManagement_Footer_DefaultAttributeTitle" : "ID_StatManagement_Footer_DefaultSkillTitle"));
		return;
	}
	FString Reason;
	if (bTrain)
	{
		UpdateTrainingFooter(Window, *Appearance, Footer, Skill.Name, Skill.TrainCreditCost,
			Model.GetAvailableSkillCredits(), Model.CanRequestTrain(SelectedStat.Id, Reason));
		return;
	}
	FAcCharacterStatValue Stat;
	if (SelectedStat.Target == EAcCharacterAdvancementTarget::Primary)
	{
		Model.FindPrimary(SelectedStat.Id, Stat);
	}
	else if (SelectedStat.Target == EAcCharacterAdvancementTarget::Vital)
	{
		Model.FindVital(SelectedStat.Id, Stat);
	}
	const bool bSkill = SelectedStat.Target == EAcCharacterAdvancementTarget::Skill;
	const bool bVital = SelectedStat.Target == EAcCharacterAdvancementTarget::Vital;
	TOptional<int32> Raw = bSkill ? TOptional<int32>() : TOptional<int32>(Stat.BaseValue);
	if (bSkill)
	{
		if (UAcMessageShadowDomain* Shadow = Owner->Subsystem->GetDomain<UAcMessageShadowDomain>())
		{
			if (const TOptional<uint32> SkillRaw = Shadow->ReadRawCharacterSkill(Owner->PresentedPlayerIid, Skill.Id))
			{
				Raw = static_cast<int32>(FMath::Min(*SkillRaw, static_cast<uint32>(MAX_int32)));
			}
			Window.SetMeterValue(0x10000247,
				Shadow->ReadSkillRaiseProgress(Owner->PresentedPlayerIid, Skill.Id).Get(0.0f));
		}
	}
	UpdateRaiseTitle(Window, Footer, bSkill ? Skill.Name : Stat.Name, bSkill ? Skill.EffectiveValue : Stat.EffectiveValue,
		Raw, bVital ? TOptional<int32>(Stat.CurrentValue) : TOptional<int32>(),
		bSkill || bVital ? Model.GetVitae().Multiplier : 1.0f);
	const int64 Cost = bSkill ? Skill.CostToRaise1 : Stat.CostToRaise1;
	Window.SetChildText(Footer, 0x10000242, Label("ID_StatManagement_Footer_XPToRaiseLabel"));
	Window.SetChildText(Footer, 0x10000243, FText::AsNumber(Cost).ToString());
	Window.SetChildText(Footer, 0x10000244, Label("ID_StatManagement_Footer_ExperienceLabel"));
	Window.SetChildText(Footer, 0x10000245, FText::AsNumber(Model.GetAvailableXp()).ToString());
	const bool bCanRaiseOne = Model.CanRequestRaise1(SelectedStat.Target, SelectedStat.Id, Reason);
	const bool bCanRaiseTen = Model.CanRequestRaise10(SelectedStat.Target, SelectedStat.Id, Reason);
	Window.SetChildGhosted(Footer, RaiseOne, !bCanRaiseOne);
	Window.SetChildGhosted(Footer, RaiseTen, !bCanRaiseTen);
	Window.SetChildVisible(Footer, RaiseTen, true);
}

void UAcRetailCharacterPages::UpdateTitles(IAcOriginalViewRetailWindow& Window)
{
	using namespace AcRetailCharacter;
	TArray<FAcRetailListRow> Rows;
	TitleRows.Reset();
	UAcTitleModel* Titles = Owner->GetTitleModel();
	if (Titles && Titles->IsValid())
	{
		Window.SetText(CurrentTitle, Titles->GetCurrentTitleName());
		for (const FAcTitleValue& Title : Titles->GetTitles())
		{
			TitleRows.Add(Title.Id);
			Rows.Add({TitleRow, {{TitleLabel, Title.Name, {}, {}}}, Title.Id == SelectedTitle ? 6u : 0u});
		}
	}
	FString Reason;
	Window.SetGhosted(SetTitle, !Titles || !Titles->CanSelectTitle(SelectedTitle, Reason));
	Window.SetLayoutList(TitlesList, TitlesLayout, Rows, INDEX_NONE);
}
