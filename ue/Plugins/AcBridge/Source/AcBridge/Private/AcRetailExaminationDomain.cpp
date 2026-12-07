#include "AcRetailExaminationDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcCore/AcSpellDat.h"
#include "AcCore/AcSpellRules.h"
#include "AcExaminationRetailLayout.h"
#include "AcFrameContext.h"
#include "AcInscriptionDomain.h"
#include "AcInventoryDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewPaperDoll.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcTargetAppraisalContent.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "AcWorldNameQuery.h"
#include "AcWorldTooltipDomain.h"
#include "MattekarCursorSubsystem.h"
#include "Blueprint/UserWidget.h"
#include "Containers/StringConv.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/Char.h"
#include "ac_bridge_protocol.h"
#include <string_view>

namespace ExaminationRetail = AcExaminationRetail;

/**
 * The item page's document retains each stock paragraph break. A row is "Label: Value".
 */
static void AppendPageLines(const FAcUiRichTooltipContent& Content, TArray<FString>& OutLines)
{
	for (const FAcUiRichTooltipLine& Line : Content.Lines)
	{
		FString Text;
		switch (Line.Kind)
		{
		case EAcUiRichTooltipLineKind::Separator:
			if (!OutLines.IsEmpty())
			{
				OutLines.Add(FString());
			}
			continue;
		case EAcUiRichTooltipLineKind::ColumnBreak:
			continue;
		case EAcUiRichTooltipLineKind::Badges:
			for (const FAcUiRichTooltipBadge& Badge : Line.Badges)
			{
				Text += Text.IsEmpty() ? Badge.Label.ToString() : TEXT(", ") + Badge.Label.ToString();
			}
			break;
		case EAcUiRichTooltipLineKind::Row:
			Text = Line.Value.IsEmpty() ? Line.Text.ToString()
				: FString::Printf(TEXT("%s: %s"), *Line.Text.ToString(), *Line.Value.ToString());
			break;
		default:
			Text = Line.Text.ToString();
			break;
		}
		TArray<FString> Parts;
		Text.ParseIntoArrayLines(Parts, false);
		OutLines.Append(Parts);
	}
	while (!OutLines.IsEmpty() && OutLines.Last().IsEmpty())
	{
		OutLines.Pop();
	}
}

/** What retail's examine pages print for a value they do not have. */
static const TCHAR* const UnknownValue = TEXT("???");

/** The text of the page fill's first entry of Kind, empty when it wrote none. */
static FString FindExamineText(const FAcUiAppraisal& Appraisal, EAcUiExamineKind Kind)
{
	const FAcUiExamineEntry* Entry = Appraisal.Examine.FindByPredicate([Kind](const FAcUiExamineEntry& Candidate)
	{
		return Candidate.Kind == Kind;
	});
	return Entry ? Entry->Value.TrimStartAndEnd() : FString();
}

/** One row of the creature page's lists: its label and its value. */
static FAcRetailListRow MakeExamineRow(uint32 TemplateKey, const FString& Label, const FString& Value,
	TOptional<uint32> ValueColor = {})
{
	FAcRetailListRow Row;
	Row.TemplateKey = TemplateKey;
	Row.Fields.Add({AcExaminationRetail::RowLabel, Label, {}, {}});
	Row.Fields.Add({AcExaminationRetail::RowValue, Value, ValueColor, {}});
	return Row;
}

/**
 * A vital as Attribute2ndInfoRegion::Update writes it from an appraisal: "???" for an unknown (zero) value; else the
 * current and maximum, health adding its share ("42/84 (50 %)"). A failed appraisal gives health its share alone
 * ("50 %") and the others "???".
 */
static FString VitalText(int32 Current, int32 Maximum, bool bSuccess, bool bShare)
{
	if (Current <= 0 || Maximum <= 0)
	{
		return UnknownValue;
	}
	// MulDiv's rounding.
	const int32 Share = static_cast<int32>((int64{100} * Current + Maximum / 2) / Maximum);
	if (bSuccess)
	{
		return bShare ? FString::Printf(TEXT("%d/%d (%d %%)"), Current, Maximum, Share)
			: FString::Printf(TEXT("%d/%d"), Current, Maximum);
	}
	return bShare ? FString::Printf(TEXT("%d %%"), Share) : FString(UnknownValue);
}

/** CSpellBase::SchoolEnumToName: schools 1 to 5, anything else "None". */
static const TCHAR* SpellSchoolName(uint32 School)
{
	static const TCHAR* const Names[] = {TEXT("War Magic"), TEXT("Life Magic"), TEXT("Item Enchantment"),
		TEXT("Creature Enchantment"), TEXT("Void Magic")};
	return School >= 1 && School <= UE_ARRAY_COUNT(Names) ? Names[School - 1] : TEXT("None");
}

/** SetManaText: the base mana with thousands commas (0 for none), then " + %d per target" when it has one. */
static FString SpellManaText(const AcCore::FSpellBase& Spell)
{
	const AcCore::FDisplayedSpellMana Mana = AcCore::GetDisplayedSpellMana(Spell);
	FString Text = TEXT("Mana: ") + FText::AsNumber(Mana.Base).ToString();
	if (Mana.PerTarget > 0)
	{
		Text += FString::Printf(TEXT(" + %d per target"), Mana.PerTarget);
	}
	return Text;
}

/** InqDuration's line: none for no duration (-1 or none at all), whole seconds under a minute, else whole minutes. */
static FString SpellDurationText(double Duration)
{
	if (Duration <= 0.0)
	{
		return FString();
	}
	return Duration < 60.0 ? FString::Printf(TEXT("Duration: %u sec."), static_cast<uint32>(Duration))
		: FString::Printf(TEXT("Duration: %u min."), static_cast<uint32>(Duration / 60.0));
}

/** DetermineSpellRange's line: none for no range, else the metres in yards. */
static FString SpellRangeText(float Meters)
{
	return Meters == 0.0f ? FString() : FString::Printf(TEXT("Range: %.1f yds."), Meters / 0.9144);
}

/** The magic skills by school (war, life, item, creature, void), as GetDisplayedSpellRange takes them. */
static constexpr int32 SchoolSkills[] = {34, 33, 32, 31, 43};

void UAcRetailExaminationDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	if (UiModel)
	{
		UiModel->OnAppraisal.AddUniqueDynamic(this, &UAcRetailExaminationDomain::HandleAppraisal);
	}
	if (UAcBridgeInput* Input = Owner.GetInputSource())
	{
		Input->OnExamineRequested().AddUObject(this, &UAcRetailExaminationDomain::HandleExamineRequested);
	}
}

void UAcRetailExaminationDomain::Deinitialize()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->OnExamineRequested().RemoveAll(this);
	}
	SetAwaitingIid(0);
	if (UiModel)
	{
		UiModel->OnAppraisal.RemoveDynamic(this, &UAcRetailExaminationDomain::HandleAppraisal);
	}
	Release();
	Surface = nullptr;
	UiModel = nullptr;
	Subsystem = nullptr;
}

void UAcRetailExaminationDomain::OnBridgeLost()
{
	Release();
	bOpen = false;
	SetAwaitingIid(0);
	CurrentIid = 0;
	Shown = FAcUiAppraisal();
	ShownSpellId = 0;
	SeenSelectionIid = 0;
}

void UAcRetailExaminationDomain::Release()
{
	FinishInscription(false);
	HideWindow();
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
	ShownLines.Reset();
	ShownSpellLines.Reset();
}

void UAcRetailExaminationDomain::HideWindow()
{
	ClearPortrait();
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface && Host->IsHosted(*Surface))
	{
		Host->ReleaseWindow(*Surface);
	}
}

void UAcRetailExaminationDomain::ClearPortrait()
{
	if (Portrait)
	{
		if (Surface)
		{
			Surface->SetViewportFigure(nullptr, {});
		}
		Portrait.Reset();
	}
}

void UAcRetailExaminationDomain::Close()
{
	FinishInscription(true);
	bOpen = false;
	HideWindow();
}

void UAcRetailExaminationDomain::SetAwaitingIid(int64 ObjectId)
{
	AwaitingIid = ObjectId;
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr)
	{
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->SetNativeOriginalExaminePending(ObjectId != 0);
		}
	}
}

void UAcRetailExaminationDomain::HandleExamineRequested(uint32 ObjectId)
{
	// A queued examine can return before the next UI tick. Apply the wait cursor at dispatch.
	SetAwaitingIid(ObjectId);
	if (EditingInscriptionItem != AwaitingIid)
	{
		FinishInscription(true);
	}
	CurrentIid = 0;
}

void UAcRetailExaminationDomain::HandleAppraisal(const FAcUiAppraisal& Appraisal)
{
	// gmExaminationUI::SetAppraiseInfo takes the answer for the object waited on, which shows the window, or for the
	// object shown, which fills it again as it stands. Any other answer is someone else's.
	if (Appraisal.Iid <= 0 || (Appraisal.Iid != AwaitingIid && Appraisal.Iid != CurrentIid))
	{
		return;
	}
	const bool bAnswersExamine = Appraisal.Iid == AwaitingIid;
	if (bAnswersExamine)
	{
		// The object's page replaces the spell page.
		SetAwaitingIid(0);
		CurrentIid = Appraisal.Iid;
		ShownSpellId = 0;
		ClearPortrait();
	}
	bNewObject |= Appraisal.Iid != Shown.Iid;
	Shown = Appraisal;
	if (bAnswersExamine)
	{
		bOpen = true;
	}
}

void UAcRetailExaminationDomain::ExamineSpell(uint32 SpellId)
{
	if (SpellId == 0u)
	{
		return;
	}
	FinishInscription(true);
	// The object examine waited on is dropped and the object shown forgotten (retail also appraises object 0, which
	// Mattekar does not send); the page fills from the client's own spell table, with no round trip, and shows.
	SetAwaitingIid(0);
	CurrentIid = 0;
	Shown = FAcUiAppraisal();
	ShownSpellId = SpellId;
	ClearPortrait();
	bNewObject = true;
	bOpen = true;
}

void UAcRetailExaminationDomain::FollowSelection(const FAcUiSelection& Selection)
{
	if (!Selection.bValid)
	{
		return;
	}
	const int64 Iid = Selection.bHasTarget ? Selection.SelectedIid : 0;
	if (Iid == SeenSelectionIid)
	{
		return;
	}
	SeenSelectionIid = Iid;
	// RecvNotice_SelectionChanged, with m_examineNewlySelectedItem (always set): while the window shows, the new
	// selection is examined and no selection hides it. An examine selects what it picks, so the object waited on or
	// shown is not asked about again.
	if (!bOpen)
	{
		return;
	}
	if (Iid <= 0)
	{
		Close();
		return;
	}
	if (Iid != AwaitingIid && Iid != Shown.Iid && UiModel)
	{
		UiModel->Examine(Iid);
	}
}

bool UAcRetailExaminationDomain::EnsureWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance)
{
	if (Window && WindowAppearance.Pin() == Appearance)
	{
		return true;
	}
	Release();
	Window = Appearance->CreateRetailWindow(ExaminationRetail::LayoutId, ExaminationRetail::RootKey);
	WindowAppearance = Appearance;
	if (!Window)
	{
		return false;
	}
	Window->SetVisible(ExaminationRetail::RootKey, true);
	bNewObject = true;
	return true;
}

UAcRetailWindowSurface* UAcRetailExaminationDomain::EnsureSurface()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (Surface || !World)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	const TWeakObjectPtr<UAcRetailExaminationDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailExaminationDomain* Domain = Weak.Get())
		{
			Domain->HandleButtonClicked(ElementId);
		}
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailExaminationDomain* Domain = Weak.Get();
		return Domain && Domain->HandleInscriptionPress(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailExaminationDomain* Domain = Weak.Get();
		return Domain && Domain->HandleInscriptionCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailExaminationDomain* Domain = Weak.Get();
		return Domain && Domain->HandleInscriptionKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailExaminationDomain* Domain = Weak.Get())
		{
			Domain->FinishInscription(true);
		}
	};
	return Surface;
}

void UAcRetailExaminationDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance || !UiModel)
	{
		// The window belongs to Original View's hosted UI: an examine answered elsewhere does not open it later.
		bOpen = false;
		Release();
		return;
	}
	FollowSelection(UiModel->GetSelection());
	if (!bOpen)
	{
		HideWindow();
		return;
	}
	UAcRetailWindowSurface* WindowSurface = EnsureWindow(Appearance) ? EnsureSurface() : nullptr;
	if (!WindowSurface)
	{
		HideWindow();
		return;
	}
	WindowSurface->Bind(Window);
	SyncPage();
	UpdatePortrait(Ctx);
	WindowSurface->Present();
	if (!Host->IsHosted(*WindowSurface))
	{
		Host->HostWindow(AcRetailUiWindow::Examination, *WindowSurface, Window);
	}
}

void UAcRetailExaminationDomain::SyncPage()
{
	if (!Window || !Subsystem)
	{
		return;
	}
	// SetAppraiseInfo picks the page by the creature profile (InqCreature), a character's by its title; ExamineSpell
	// picks the spell page. SetActiveExamineUI then shows that page and hides the others. The creature and the character
	// page share one field and differ in their headers (CreatureExamineUI::Show, CharExamineUI::Show).
	const bool bSpell = ShownSpellId != 0u;
	const bool bCreature = !bSpell && Shown.bHasCreature;
	const bool bCharacter = bCreature && Shown.bCharacter;
	static constexpr uint32 ViewportText[] = {
		ExaminationRetail::AttributeList, ExaminationRetail::AllegianceText, ExaminationRetail::MiscInfoList,
	};
	Window->SetViewportForeground(bCreature ? TConstArrayView<uint32>(ViewportText) : TConstArrayView<uint32>());
	Window->SetVisible(ExaminationRetail::ItemPage, !bSpell && !bCreature);
	Window->SetVisible(ExaminationRetail::CreaturePage, bCreature);
	Window->SetVisible(ExaminationRetail::CreatureHeader, bCreature && !bCharacter);
	Window->SetVisible(ExaminationRetail::CharacterHeader, bCharacter);
	Window->SetVisible(ExaminationRetail::SpellPage, bSpell);
	if (bSpell)
	{
		SyncSpellPage();
		return;
	}

	const int64 Iid = Shown.Iid;
	const UAcUiInventoryModel* InventoryModel = Subsystem->GetInventoryModel();
	FAcUiInventoryItem Owned;
	const bool bOwned = InventoryModel && InventoryModel->FindItem(Iid, Owned);
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem->GetDomain<UAcWorldTooltipDomain>();
	const FAcWorldNameEntry* Entry = WorldTooltip && Iid > 0 && Iid <= MAX_uint32
		? WorldTooltip->GetNameQuery().Find(static_cast<uint32>(Iid)) : nullptr;
	const bool bNamed = Entry && Entry->IsNamed();

	// SetTitleText: the name, or "%d %s" with the stack's count for more than one. The character page's fill then puts
	// the character's rank title and name there.
	FString Name = Shown.bHasName ? Shown.Name : FString();
	if (Name.IsEmpty())
	{
		Name = bNamed ? Entry->Name : bOwned ? Owned.Name : FString();
	}
	const int32 Stack = bOwned ? Owned.StackSize
		: bNamed ? static_cast<int32>(FMath::Min<uint32>(Entry->StackSize, static_cast<uint32>(MAX_int32))) : 0;
	const FString RankTitle = bCharacter ? FindExamineText(Shown, EAcUiExamineKind::Title) : FString();
	Window->SetText(ExaminationRetail::DisplayedName, !RankTitle.IsEmpty() ? RankTitle
		: AcTargetHud::MakeTitle(Name, bNamed ? Entry->Name : FString(), Stack, 0).ToString());
	if (bCreature)
	{
		SyncCreaturePage(bCharacter);
	}
	else
	{
		SyncItemPage();
	}
}

void UAcRetailExaminationDomain::SyncItemPage()
{
	const int64 Iid = Shown.Iid;
	const UAcUiInventoryModel* InventoryModel = Subsystem->GetInventoryModel();

	// The examine lines, in retail's order (re/offsets/item-examine-panel.md). The floating window has no value or
	// burden fields, so those come first in the text, as ItemExamineUI::SetAppraiseInfo puts them there without one.
	FAcUiInventoryDetail Detail;
	const bool bDetail = InventoryModel && InventoryModel->GetItemDetail(Iid, Detail) && Detail.Iid == Iid;
	const FAcUiRichTooltipContent Content = AcTargetAppraisalContent::Build(Shown, bDetail ? &Detail : nullptr,
		Subsystem->GetMagicModel(), nullptr, Subsystem->GetInventoryDomain(), AcTargetAppraisalContent::EStyle::RetailExamination);
	TArray<FString> Lines;
	AppendPageLines(Content, Lines);
	if (bNewObject || Lines != ShownLines)
	{
		ShownLines = MoveTemp(Lines);
		Window->SetTextDocument(ExaminationRetail::ItemText, ShownLines);
	}
	if (bNewObject)
	{
		// A new object's lines start from the top (ScrollToPosition(0)).
		Window->ScrollLogToOffset(ExaminationRetail::ItemText, 0);
		bNewObject = false;
	}

	// SetInscription: an item that takes an inscription shows the field; with no scribe it prompts, with words it shows
	// them signed "--" and the scribe's name.
	const FAcItemInscription* Inscription = bDetail ? &Detail.Extras.Inscription : nullptr;
	const bool bInscribable = Inscription && Inscription->Has(AC_ITEM_INSCRIPTION_READ) &&
		Inscription->Has(AC_ITEM_INSCRIPTION_INSCRIBABLE);
	Window->SetVisible(ExaminationRetail::InscriptionText, bInscribable);
	Window->SetVisible(ExaminationRetail::InscriptionSignature, bInscribable);
	if (!bInscribable)
	{
		FinishInscription(false);
		return;
	}
	const FString Words = Detail.TextState == static_cast<int32>(AC_ITEM_DETAIL_KNOWN) ? Detail.Text : FString();
	const bool bInscribed = !Inscription->ScribeName.IsEmpty() && !Words.IsEmpty();
	if (EditingInscriptionItem != 0)
	{
		const UAcInscriptionDomain* Authority = GetInscriptionAuthority();
		if (EditingInscriptionItem != Iid || !Shown.bSuccess || !Authority ||
			Authority->GetAvailability(Iid) != EAcInscriptionAvailability::Available)
		{
			FinishInscription(false);
		}
	}
	const bool bEditing = EditingInscriptionItem != 0;
	Window->SetState(ExaminationRetail::InscriptionText,
		bInscribed || bEditing ? ExaminationRetail::InscribedState : ExaminationRetail::UninscribedState);
	Window->SetWrappedText(ExaminationRetail::InscriptionText, bEditing ? InscriptionDraft : bInscribed ? Words
		: Inscription->ScribeName.IsEmpty() ? FString(TEXT("<Inscribe here>")) : FString());
	Window->SetTextCaret(ExaminationRetail::InscriptionText, bEditing ? TOptional<int32>(InscriptionCaret) : TOptional<int32>());
	Window->SetText(ExaminationRetail::InscriptionSignature, bInscribed ? TEXT("--") + Inscription->ScribeName : FString());
}

UAcInscriptionDomain* UAcRetailExaminationDomain::GetInscriptionAuthority() const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	return Inventory ? Inventory->GetInscription() : nullptr;
}

bool UAcRetailExaminationDomain::HandleInscriptionPress(const FIntPoint& Pixel)
{
	UAcInscriptionDomain* Inscription = GetInscriptionAuthority();
	FIntRect Box{};
	const int64 Iid = Shown.Iid;
	if (!bOpen || !Shown.bSuccess || Shown.bHasCreature || ShownSpellId || !Window || !Surface || !Inscription ||
		!Window->FindElementRect(ExaminationRetail::InscriptionText, Box) || !Box.Contains(Pixel) ||
		Inscription->GetAvailability(Iid) != EAcInscriptionAvailability::Available)
	{
		FinishInscription(true);
		return false;
	}
	if (EditingInscriptionItem != Iid)
	{
		FinishInscription(true);
		EditingInscriptionItem = Iid;
		InscriptionDraft = Inscription->GetInscription(Iid);
		Window->SetState(ExaminationRetail::InscriptionText, ExaminationRetail::InscribedState);
		Window->SetWrappedText(ExaminationRetail::InscriptionText, InscriptionDraft);
	}
	InscriptionCaret = Window->FindWrappedTextCaretAt(ExaminationRetail::InscriptionText, Pixel).Get(InscriptionDraft.Len());
	Surface->BeginKeyboardEdit();
	return true;
}

bool UAcRetailExaminationDomain::HandleInscriptionCharacter(TCHAR Character)
{
	if (EditingInscriptionItem == 0)
	{
		return false;
	}
	if (Character == TEXT('\n') || !FChar::IsControl(Character))
	{
		FString Insertion;
		Insertion.AppendChar(Character);
		ReplaceInscriptionText(InscriptionCaret, 0, Insertion);
	}
	return true;
}

bool UAcRetailExaminationDomain::HandleInscriptionKey(const FKeyEvent& Event)
{
	if (EditingInscriptionItem == 0)
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	const int32 Length = InscriptionDraft.Len();
	if (Key == EKeys::Escape || Key == EKeys::Tab)
	{
		FinishInscription(true);
	}
	else if (Event.IsControlDown() && Key == EKeys::V)
	{
		FString Paste;
		FPlatformApplicationMisc::ClipboardPaste(Paste);
		ReplaceInscriptionText(InscriptionCaret, 0, Paste);
	}
	else if (Key == EKeys::Enter)
	{
		HandleInscriptionCharacter(TEXT('\n'));
	}
	else if (Key == EKeys::BackSpace && InscriptionCaret > 0)
	{
		ReplaceInscriptionText(InscriptionCaret - 1, 1, FString());
	}
	else if (Key == EKeys::Delete && InscriptionCaret < Length)
	{
		ReplaceInscriptionText(InscriptionCaret, 1, FString());
	}
	else if (Key == EKeys::Left || Key == EKeys::Right)
	{
		InscriptionCaret = FMath::Clamp(InscriptionCaret + (Key == EKeys::Left ? -1 : 1), 0, Length);
	}
	else if (Key == EKeys::Home || Key == EKeys::End)
	{
		InscriptionCaret = Key == EKeys::Home ? 0 : Length;
	}
	else if (Window && (Key == EKeys::Up || Key == EKeys::Down))
	{
		Window->SetWrappedText(ExaminationRetail::InscriptionText, InscriptionDraft);
		InscriptionCaret = Window->MoveWrappedTextCaret(ExaminationRetail::InscriptionText, InscriptionCaret,
			Key == EKeys::Up ? -1 : 1).Get(InscriptionCaret);
	}
	return true;
}

void UAcRetailExaminationDomain::ReplaceInscriptionText(int32 Start, int32 Count, const FString& Insertion)
{
	// The stock field admits 300 characters. Budget for the retained text so input cannot truncate its suffix.
	constexpr int32 CharacterLimit = 300;
	const FString Prefix = InscriptionDraft.Left(Start);
	const FString Suffix = InscriptionDraft.Mid(Start + Count);
	const int32 AvailableCharacters = FMath::Max(0, CharacterLimit - Prefix.Len() - Suffix.Len());
	FString Accepted = UAcInscriptionDomain::FilterText(Insertion).Left(AvailableCharacters);
	const int32 RetainedBytes = FTCHARToUTF8(*Prefix, Prefix.Len()).Length() + FTCHARToUTF8(*Suffix, Suffix.Len()).Length();
	const int32 AvailableBytes = FMath::Max(0, static_cast<int32>(AC_INSCRIPTION_TEXT_MAX) - 1 - RetainedBytes);
	while (FTCHARToUTF8(*Accepted, Accepted.Len()).Length() > AvailableBytes)
	{
		Accepted.LeftChopInline(1, EAllowShrinking::No);
	}
	InscriptionDraft = Prefix + Accepted + Suffix;
	InscriptionCaret = Start + Accepted.Len();
}

void UAcRetailExaminationDomain::FinishInscription(bool bCommit)
{
	if (EditingInscriptionItem == 0)
	{
		return;
	}
	// Clear the edit before relinquishing focus, which can synchronously report focus loss again.
	const int64 Iid = EditingInscriptionItem;
	EditingInscriptionItem = 0;
	const FString Draft = MoveTemp(InscriptionDraft);
	InscriptionCaret = 0;
	if (Window)
	{
		Window->SetTextCaret(ExaminationRetail::InscriptionText, {});
	}
	if (Surface)
	{
		Surface->EndKeyboardEdit();
	}
	if (bCommit)
	{
		if (UAcInscriptionDomain* Inscription = GetInscriptionAuthority())
		{
			Inscription->Inscribe(Iid, Draft);
		}
	}
}

void UAcRetailExaminationDomain::UpdatePortrait(const FAcFrameContextV2& Context)
{
	FIntRect Viewport{};
	UAcRuntimeContentCacheDomain* Cache = Subsystem->GetDomain<UAcRuntimeContentCacheDomain>();
	if (ShownSpellId != 0u || !Shown.bHasCreature || Shown.Iid <= 0 || Shown.Iid > MAX_uint32)
	{
		ClearPortrait();
		return;
	}
	if (!Cache || !Window->FindElementRect(ExaminationRetail::PaperDoll, Viewport))
	{
		Surface->SetViewportFigure(nullptr, {});
		return;
	}
	if (!Portrait)
	{
		Portrait = MakeShared<AcOriginalView::FPaperDoll>();
	}
	const bool bReady = Portrait->UpdateExamine(Context, *Cache, static_cast<uint32>(Shown.Iid), Viewport.Size());
	Surface->SetViewportFigure(bReady ? Portrait->GetTarget() : nullptr, Viewport);
}

void UAcRetailExaminationDomain::SyncCreaturePage(bool bCharacter)
{
	// The item page's lines start over when it shows again.
	ShownLines.Reset();
	bNewObject = false;

	// BasicCreatureExamineUI::SetAppraiseInfo: the level (int 25), "???" without one.
	Window->SetText(ExaminationRetail::LevelValue, Shown.bHasLevel && Shown.Level > 0 ? FString::FromInt(Shown.Level)
		: FString(UnknownValue));

	// The attribute rows in the order the page builds them (AttributeInfoRegion), then the vitals
	// (Attribute2ndInfoRegion), health with its share.
	const auto Attribute = [](int64 Value) { return Value > 0 ? FString::Printf(TEXT("%lld"), Value) : FString(UnknownValue); };
	// Retail uses the yellow failed-assessment font for values on both creature pages.
	const TOptional<uint32> ValueColor = Shown.bSuccess ? TOptional<uint32>() : TOptional<uint32>(0xFFFFFF00u);
	const auto MakeAttributeRow = [ValueColor](const TCHAR* Label, const FString& Value)
	{
		return MakeExamineRow(ExaminationRetail::AttributeRow, Label, Value, ValueColor);
	};
	const TArray<FAcRetailListRow> Attributes = {
		MakeAttributeRow(TEXT("Strength"), Attribute(Shown.CreatureStrength)),
		MakeAttributeRow(TEXT("Endurance"), Attribute(Shown.CreatureEndurance)),
		MakeAttributeRow(TEXT("Coordination"), Attribute(Shown.CreatureCoordination)),
		MakeAttributeRow(TEXT("Quickness"), Attribute(Shown.CreatureQuickness)),
		MakeAttributeRow(TEXT("Focus"), Attribute(Shown.CreatureFocus)),
		MakeAttributeRow(TEXT("Self"), Attribute(Shown.CreatureSelf)),
		MakeAttributeRow(TEXT("Health"), VitalText(Shown.CreatureHealth, Shown.CreatureHealthMax, Shown.bSuccess, true)),
		MakeAttributeRow(TEXT("Stamina"), VitalText(Shown.CreatureStamina, Shown.CreatureStaminaMax, Shown.bSuccess, false)),
		MakeAttributeRow(TEXT("Mana"), VitalText(Shown.CreatureMana, Shown.CreatureManaMax, Shown.bSuccess, false)),
	};
	Window->SetLayoutList(ExaminationRetail::AttributeList, ExaminationRetail::LayoutId, Attributes, INDEX_NONE);

	// The page's own fill in the client's words (the bridge carries them): a creature's type, or a character's heritage,
	// profession, PK status and allegiance; then the misc-info rows (AddLineToMiscInfo), blank where retail leaves a row
	// blank. The allegiance name shares the field, so a creature clears it.
	const auto Headline = [this](bool bShown, EAcUiExamineKind Kind) { return bShown ? FindExamineText(Shown, Kind) : FString(); };
	Window->SetText(ExaminationRetail::CreatureType, Headline(!bCharacter, EAcUiExamineKind::Species));
	Window->SetText(ExaminationRetail::HeritageText, Headline(bCharacter, EAcUiExamineKind::Heritage));
	Window->SetText(ExaminationRetail::ProfessionText, Headline(bCharacter, EAcUiExamineKind::Profession));
	Window->SetText(ExaminationRetail::PlayerKillerText, Headline(bCharacter, EAcUiExamineKind::PkStatus));
	Window->SetText(ExaminationRetail::AllegianceText, Headline(bCharacter, EAcUiExamineKind::Allegiance));
	TArray<FAcRetailListRow> MiscInfo;
	for (const FAcUiExamineEntry& Line : Shown.Examine)
	{
		if (Line.Kind == EAcUiExamineKind::Line)
		{
			MiscInfo.Add(MakeExamineRow(ExaminationRetail::MiscInfoRow, Line.Label, Line.Value));
		}
	}
	Window->SetLayoutList(ExaminationRetail::MiscInfoList, ExaminationRetail::LayoutId, MiscInfo, INDEX_NONE);
}

void UAcRetailExaminationDomain::SyncSpellPage()
{
	// ExamineSpell looks the spell up without checking it: an unknown id fills from an empty spell.
	static const AcCore::FSpellBase EmptySpell;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = WindowAppearance.Pin();
	const AcCore::FSpellBase* Found = Appearance ? Appearance->FindRetailSpell(ShownSpellId) : nullptr;
	const AcCore::FSpellBase& Spell = Found ? *Found : EmptySpell;
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	const auto IsHeld = [Inventory](uint32 WeenieClass)
	{
		return WeenieClass != 0u && Inventory && Inventory->CountHeld(WeenieClass) > 0;
	};

	// The title, the school, the mana with its cost per target, the duration and the range.
	Window->SetText(ExaminationRetail::DisplayedName, ANSI_TO_TCHAR(Spell.Name.c_str()));
	Window->SetText(ExaminationRetail::SchoolText, FString(TEXT("School: ")) + SpellSchoolName(Spell.School));
	Window->SetText(ExaminationRetail::ManaText, SpellManaText(Spell));
	Window->SetText(ExaminationRetail::DurationText, SpellDurationText(Spell.Duration));
	// The range's skill is retail's InqSkillLevel (its trained start and the ranks bought), which the core's character
	// projection carries; a bridge-only character has just the base value, which adds the attribute part
	// (re/wire/ui-examination.md, "Not hosted").
	std::array<int32_t, 5> Skills{};
	const UAcCharacterModel* Character = Subsystem->GetCharacterModel();
	for (int32 School = 0; School < UE_ARRAY_COUNT(SchoolSkills); ++School)
	{
		FAcCharacterSkillValue Skill;
		if (Character && Character->FindSkill(SchoolSkills[School], Skill))
		{
			Skills[School] = Skill.bLevelKnown ? Skill.Level : Skill.BaseValue;
		}
	}
	Window->SetText(ExaminationRetail::RangeText, SpellRangeText(AcCore::GetDisplayedSpellRange(Spell, Skills)));

	// The icon as the spell bar composes it, its level bubble from the formula's scarab.
	FAcOriginalViewItemSlot Icon;
	Icon.bHasItem = Spell.Icon != 0u;
	Icon.Icon = Spell.Icon;
	Icon.bSpell = true;
	Icon.SpellPowerLevel = AcCore::GetSpellScarabLevel(Spell);
	Icon.SpellBitfield = Spell.Flags;
	Window->SetElementItemIcon(ExaminationRetail::SpellIcon, Icon);

	// GetAppropriateSpellFormula: the scarab-only formula while the school's magic pack is held, else the one customized
	// for the account; the spell table's own while the account is unknown.
	const bool bScarabOnly = AcCore::UsesScarabOnlyFormula(Spell, {},
		Appearance && IsHeld(Appearance->FindRetailMagicSchoolPack(Spell.School)));
	AcCore::FSpellFormula Formula = Spell.Formula;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	if (bScarabOnly)
	{
		AcCore::ResolveSpellFormulaFromSeed(Spell, 0u, true, Formula);
	}
	else if (Reader && Reader->IsNative())
	{
		const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		const FString Account = Lobby ? Lobby->GetLoginAccountName() : FString();
		if (!Account.IsEmpty())
		{
			const FTCHARToUTF8 AccountBytes(*Account);
			AcCore::ResolveSpellFormula(Spell, std::string_view(AccountBytes.Get(), AccountBytes.Length()), false,
				Formula);
		}
	}
	else if (Reader && Inventory && Inventory->GetPlayerIid() == UiModel->GetVitals().PlayerIid)
	{
		uint32 Seed = 0;
		if (Reader->ReadRetailSpellFormulaSeed(Inventory->GetPlayerIid(), Inventory->GetPlayerEpoch(), Seed))
		{
			AcCore::ResolveSpellFormulaFromSeed(Spell, Seed, false, Formula);
		}
	}
	int32 ComponentCount = 0;
	for (const uint32 Component : Formula)
	{
		ComponentCount += Component != 0u ? 1 : 0;
	}

	// The text: the description, then a blank line, "COMPONENTS:" and a line per component shown. Each component with an
	// icon is a formula row, its overlay shown while the player holds none of it (UpdateComponents).
	TArray<FString> Lines;
	if (!Spell.Description.empty())
	{
		FString(ANSI_TO_TCHAR(Spell.Description.c_str())).ParseIntoArrayLines(Lines, false);
	}
	if (ComponentCount > 0)
	{
		Lines.Add(FString());
		Lines.Add(TEXT("COMPONENTS:"));
	}
	TArray<FAcRetailListRow> Rows;
	for (const uint32 ComponentId : Formula)
	{
		FAcRetailSpellComponent Component;
		if (ComponentId == 0u || !Appearance || !Appearance->FindRetailSpellComponentById(ComponentId, Component) ||
			Component.Icon == 0u)
		{
			continue;
		}
		FAcOriginalViewItemSlot ComponentIcon;
		ComponentIcon.bHasItem = true;
		ComponentIcon.Icon = Component.Icon;
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = ExaminationRetail::FormulaRow;
		FAcRetailListField& IconField = Row.Fields.AddDefaulted_GetRef();
		IconField.ElementId = ExaminationRetail::FormulaRow;
		IconField.ItemIcon = ComponentIcon;
		FAcRetailListField& GhostField = Row.Fields.AddDefaulted_GetRef();
		GhostField.ElementId = ExaminationRetail::FormulaGhost;
		GhostField.bVisible = !IsHeld(Component.WeenieClass);
		Lines.Add(TEXT("     ") + Component.Name);
	}
	if (bNewObject || Lines != ShownSpellLines)
	{
		ShownSpellLines = MoveTemp(Lines);
		Window->SetTextDocument(ExaminationRetail::SpellText, ShownSpellLines);
	}
	if (bNewObject)
	{
		Window->ScrollLogToOffset(ExaminationRetail::SpellText, 0);
		bNewObject = false;
	}

	// The list is centred on its layout spot, one icon wide per component.
	if (ComponentCount > 0)
	{
		const int32 Size = ExaminationRetail::FormulaIconSize;
		Window->MoveElementTo(ExaminationRetail::FormulaList,
			FIntPoint(ExaminationRetail::FormulaListX - Size / 2 * (ComponentCount - 1), ExaminationRetail::FormulaListY));
		Window->ResizeElement(ExaminationRetail::FormulaList, FIntPoint(Size * ComponentCount, Size));
	}
	Window->SetLayoutList(ExaminationRetail::FormulaList, ExaminationRetail::LayoutId, Rows, INDEX_NONE);
}

void UAcRetailExaminationDomain::HandleButtonClicked(uint32 ElementId)
{
	if (ElementId == ExaminationRetail::CloseButton)
	{
		Close();
	}
}
