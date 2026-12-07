#include "AcMusicLabWidget.h"

#include "AcMusicDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiWindowFrame.h"

#define LOCTEXT_NAMESPACE "AcMusicLab"

static FName MusicChoiceKey(int32 Value)
{
	return FName(*FString::FromInt(Value));
}

static FText MusicBiomeLabel(EAcMusicBiome Biome)
{
	switch (Biome)
	{
	case EAcMusicBiome::Forest: return LOCTEXT("Forest", "Forest");
	case EAcMusicBiome::Desert: return LOCTEXT("Desert", "Desert");
	case EAcMusicBiome::Snow: return LOCTEXT("Snow", "Snow");
	case EAcMusicBiome::Interior: return LOCTEXT("Interior", "Indoors");
	case EAcMusicBiome::Highlands: return LOCTEXT("Highlands", "Highlands");
	case EAcMusicBiome::Marsh: return LOCTEXT("Marsh", "Marsh");
	case EAcMusicBiome::Coast: return LOCTEXT("Coast", "Coast");
	default: return LOCTEXT("Grassland", "Grassland");
	}
}

static FText MusicPhraseLabel(EAcMusicPhrase Phrase)
{
	switch (Phrase)
	{
	case EAcMusicPhrase::Development: return LOCTEXT("Developing", "Developing");
	case EAcMusicPhrase::Release: return LOCTEXT("Settling", "Settling");
	case EAcMusicPhrase::Rest: return LOCTEXT("Quiet", "Quiet");
	default: return LOCTEXT("Opening", "Opening");
	}
}

static void AddMusicRow(UVerticalBox& Body, UWidget& Widget)
{
	Body.AddChildToVerticalBox(&Widget)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcUiKitMetrics::StateBlockLineGap));
}

UAcMusicLabWidget::UAcMusicLabWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("MusicLab");
}

void UAcMusicLabWidget::BindDomain(UAcMusicDomain& InDomain)
{
	Domain = &InDomain;
	ShowState(InDomain.GetLabState());
}

void UAcMusicLabWidget::ShowState(const FAcMusicLabState& InState)
{
	State = InState;
	Refresh();
}

void UAcMusicLabWidget::SetLabOpen(bool bOpen)
{
	bLabOpen = bOpen;
	if (!bOpen)
	{
		bGalleryPose = false;
		LastShownMelody = INDEX_NONE;
	}
	SetVisibility(bOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	Refresh();
}

void UAcMusicLabWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetLabOpen(bLabOpen);
}

TSharedRef<SWidget> UAcMusicLabWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MusicLabCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(HudPanelId);
		const FVector2D DefaultSize = Descriptor ? Descriptor->DefaultSize : FVector2D(480.0, 620.0);
		const FVector2D MinimumSize = Descriptor ? Descriptor->MinSize : FVector2D(400.0, 400.0);
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MusicLabFrame"));
		Frame->SetWidthOverride(DefaultSize.X);
		Frame->SetHeightOverride(DefaultSize.Y);
		UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame);
		FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
		FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
		FrameSlot->SetAutoSize(true);
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinimumSize);
		Chrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("MusicLabWindowFrame"));
		Chrome->SetTitle(LOCTEXT("Title", "Music lab"));
		Frame->AddChild(Chrome);
		UScrollBox* Scroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("MusicLabScroll"));
		Scroll->SetAnimateWheelScrolling(false);
		Chrome->AddChild(Scroll);
		UVerticalBox* Body = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MusicLabBody"));
		Scroll->AddChild(Body);
		BuildBody(*Body);
		UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MusicLabActions"));
		Restore = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MusicLabRestore"));
		Restore->SetLabel(LOCTEXT("Restore", "Restore automatic"));
		Restore->OnPayloadClicked().AddUObject(this, &UAcMusicLabWidget::HandleRestore);
		Actions->AddChildToHorizontalBox(Restore)->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::ConfirmationButtonGap, 0.0f));
		Record = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MusicLabRecord"));
		Record->OnPayloadClicked().AddUObject(this, &UAcMusicLabWidget::HandleRecord);
		Actions->AddChildToHorizontalBox(Record);
		Chrome->SetFooterActions(Actions);
	}
	TSharedRef<SWidget> Result = Super::RebuildWidget();
	Refresh();
	return Result;
}

void UAcMusicLabWidget::BuildBody(UVerticalBox& Body)
{
	const auto AddText = [this, &Body](FName Name, const FText& Text, AcTextStyle::EAcTextRole Role)
	{
		UTextBlock* Label = AcTextStyle::MakeText(WidgetTree, Name, Text, Role, AcTextStyle::EAcTextSurface::Hud);
		Label->SetAutoWrapText(true);
		AddMusicRow(Body, *Label);
		return Label;
	};
	NowPlaying = AddText(TEXT("MusicLabNowPlaying"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Heading);
	Phrase = AddText(TEXT("MusicLabPhrase"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body);
	Layers = AddText(TEXT("MusicLabLayers"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body);
	Volume = AddText(TEXT("MusicLabVolume"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Caption);
	const auto AddCheck = [this, &Body](FName Name, const FText& Label)
	{
		UAcUiCheckBox* Check = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), Name);
		Check->SetLabel(Label);
		Check->GetLabelText()->SetAutoWrapText(true);
		Check->OnPayloadCheckChanged().AddUObject(this, &UAcMusicLabWidget::HandleCheck);
		AddMusicRow(Body, *Check);
		return Check;
	};
	Enabled = AddCheck(TEXT("MusicLabEnabled"), LOCTEXT("Enabled", "Play music"));
	Preview = AddCheck(TEXT("MusicLabPreview"), LOCTEXT("Preview", "Audition music"));
	UAcTooltipWidget::Apply(Preview, LOCTEXT("PreviewTip", "Hear music with either Audio Sources setting. Requires a character in the world."));
	AddText(TEXT("MusicLabHelp"), LOCTEXT("Help", "Automatic follows your surroundings. Choose a setting below to hear a different mood. Changes last for this session."), AcTextStyle::EAcTextRole::Caption);
	const auto AddChoice = [this, &Body, &AddText](FName Name, const FText& Label, const TArray<FAcUiDropdownOption>& Options)
	{
		AddText(FName(*(Name.ToString() + TEXT("Label"))), Label, AcTextStyle::EAcTextRole::Caption);
		UAcUiDropdown* Dropdown = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), Name);
		Dropdown->SetAccessibleLabel(Label);
		Dropdown->SetOptions(Options);
		Dropdown->OnDropdownKeyChanged().AddUObject(this, &UAcMusicLabWidget::HandleChoice);
		AddMusicRow(Body, *Dropdown);
		return Dropdown;
	};
	TArray<FAcUiDropdownOption> Biomes{{MusicChoiceKey(-1), LOCTEXT("Automatic", "Automatic")}};
	for (int32 Index = 0; Index <= static_cast<int32>(EAcMusicBiome::Coast); ++Index)
	{
		Biomes.Add({MusicChoiceKey(Index), MusicBiomeLabel(static_cast<EAcMusicBiome>(Index))});
	}
	Biome = AddChoice(TEXT("MusicLabBiome"), LOCTEXT("Environment", "Environment"), Biomes);
	Danger = AddChoice(TEXT("MusicLabDanger"), LOCTEXT("Tension", "Tension"), {
		{MusicChoiceKey(-1), LOCTEXT("Automatic", "Automatic")},
		{MusicChoiceKey(0), LOCTEXT("Calm", "Calm")},
		{MusicChoiceKey(25), LOCTEXT("Watchful", "Watchful")},
		{MusicChoiceKey(60), LOCTEXT("Dangerous", "Dangerous")},
		{MusicChoiceKey(100), LOCTEXT("Intense", "Intense")}});
	Creature = AddChoice(TEXT("MusicLabCreature"), LOCTEXT("Creature", "Creature theme"), {
		{MusicChoiceKey(-1), LOCTEXT("Automatic", "Automatic")},
		{MusicChoiceKey(0), LOCTEXT("NoCreature", "None")},
		{MusicChoiceKey(1), LOCTEXT("Drudge", "Drudge")},
		{MusicChoiceKey(2), LOCTEXT("Insect", "Insect")},
		{MusicChoiceKey(3), LOCTEXT("Beast", "Beast")},
		{MusicChoiceKey(4), LOCTEXT("Undead", "Undead")},
		{MusicChoiceKey(5), LOCTEXT("OtherCreature", "Other creatures")},
		{MusicChoiceKey(6), LOCTEXT("Lugian", "Lugian")},
		{MusicChoiceKey(7), LOCTEXT("Virindi", "Virindi")},
		{MusicChoiceKey(8), LOCTEXT("Banderling", "Banderlings")},
		{MusicChoiceKey(9), LOCTEXT("Tusker", "Tuskers")},
		{MusicChoiceKey(10), LOCTEXT("Golem", "Golems")},
		{MusicChoiceKey(11), LOCTEXT("Shadow", "Shadows")},
		{MusicChoiceKey(12), LOCTEXT("Grievver", "Grievvers")},
		{MusicChoiceKey(13), LOCTEXT("Tumerok", "Tumeroks")},
		{MusicChoiceKey(14), LOCTEXT("Monouga", "Monougas")},
		{MusicChoiceKey(15), LOCTEXT("Burun", "Buruns")},
		{MusicChoiceKey(16), LOCTEXT("Mosswart", "Mosswarts")},
		{MusicChoiceKey(17), LOCTEXT("Idol", "Idols")},
		{MusicChoiceKey(18), LOCTEXT("Olthoi", "Olthoi")},
		{MusicChoiceKey(19), LOCTEXT("Shreth", "Shreth")},
		{MusicChoiceKey(20), LOCTEXT("Armoredillo", "Armoredillos")},
		{MusicChoiceKey(21), LOCTEXT("Wisp", "Wisps")},
		{MusicChoiceKey(22), LOCTEXT("Sclavus", "Sclavus")},
		{MusicChoiceKey(23), LOCTEXT("Rat", "Rats")},
		{MusicChoiceKey(24), LOCTEXT("Moarsman", "Moarsmen")},
		{MusicChoiceKey(25), LOCTEXT("Elemental", "Other elementals")},
		{MusicChoiceKey(26), LOCTEXT("HollowMinion", "Hollow minions")},
		{MusicChoiceKey(27), LOCTEXT("Simulacrum", "Simulacra")},
		{MusicChoiceKey(28), LOCTEXT("Touched", "The touched (hollow minions)")},
		{MusicChoiceKey(29), LOCTEXT("Niffis", "Niffis")},
		{MusicChoiceKey(30), LOCTEXT("Reedshark", "Reedsharks")},
		{MusicChoiceKey(31), LOCTEXT("Crystal", "Crystals")},
		{MusicChoiceKey(32), LOCTEXT("Ursuin", "Ursuin")},
		{MusicChoiceKey(33), LOCTEXT("Gromnie", "Gromnies")},
		{MusicChoiceKey(34), LOCTEXT("ShallowsShark", "Shallows sharks")},
		{MusicChoiceKey(35), LOCTEXT("ViamontianKnight", "Viamontian knights")},
		{MusicChoiceKey(36), LOCTEXT("Slithis", "Slithis")},
		{MusicChoiceKey(37), LOCTEXT("Eater", "Eaters")},
		{MusicChoiceKey(38), LOCTEXT("Zefir", "Zefirs")},
		{MusicChoiceKey(39), LOCTEXT("Mattekar", "Mattekars")},
		{MusicChoiceKey(40), LOCTEXT("Carenzi", "Carenzi")},
		{MusicChoiceKey(41), LOCTEXT("Remoran", "Remoran")},
		{MusicChoiceKey(42), LOCTEXT("Ruschk", "Ruschk")},
		{MusicChoiceKey(43), LOCTEXT("Mite", "Mites")},
		{MusicChoiceKey(44), LOCTEXT("Chittick", "Chitticks")},
		{MusicChoiceKey(45), LOCTEXT("Thrungus", "Thrungus")},
		{MusicChoiceKey(46), LOCTEXT("Mukkir", "Mukkir")},
		{MusicChoiceKey(47), LOCTEXT("Knath", "K'nath")},
		{MusicChoiceKey(48), LOCTEXT("Fiun", "Fiun")},
		{MusicChoiceKey(49), LOCTEXT("GearKnight", "Gear knights")},
		{MusicChoiceKey(50), LOCTEXT("Margul", "Margul")},
		{MusicChoiceKey(51), LOCTEXT("Siraluun", "Siraluun")},
		{MusicChoiceKey(52), LOCTEXT("Harvest", "Harvest creatures")},
		{MusicChoiceKey(53), LOCTEXT("Toys", "Toys")},
		{MusicChoiceKey(54), LOCTEXT("Snowman", "Snowmen")},
		{MusicChoiceKey(55), LOCTEXT("FireElemental", "Fire elementals")},
		{MusicChoiceKey(56), LOCTEXT("FrostElemental", "Frost elementals")},
		{MusicChoiceKey(57), LOCTEXT("LightningElemental", "Lightning elementals")},
		{MusicChoiceKey(58), LOCTEXT("AcidElemental", "Acid elementals")},
		{MusicChoiceKey(59), LOCTEXT("Outlaw", "Outlaws")},
		{MusicChoiceKey(60), LOCTEXT("Anekshay", "Anekshay")},
		{MusicChoiceKey(61), LOCTEXT("Gurog", "Gurogs")}});
	Instrument = AddChoice(TEXT("MusicLabInstrument"), LOCTEXT("Instrument", "Play along"), {
		{MusicChoiceKey(0), LOCTEXT("InstrumentOff", "Off")},
		{MusicChoiceKey(1), LOCTEXT("Lute", "Lute")},
		{MusicChoiceKey(2), LOCTEXT("Flute", "Flute")},
		{MusicChoiceKey(3), LOCTEXT("Drum", "Drum")}});
	AddText(TEXT("MusicLabMelodyLabel"), LOCTEXT("Melody", "Melody"), AcTextStyle::EAcTextRole::Caption);
	Melody = WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), TEXT("MusicLabMelody"));
	LastShownMelody = INDEX_NONE;
	Melody->SetRange(1, 10);
	Melody->SetValueName(LOCTEXT("Melody", "Melody"));
	Melody->OnStepperValueChanged().AddUObject(this, &UAcMusicLabWidget::HandleMelody);
	AddMusicRow(Body, *Melody);
}

void UAcMusicLabWidget::Refresh()
{
	if (!Chrome)
	{
		return;
	}
	const FAcMusicLabState& Shown = bGalleryPose ? GalleryState : State;
	const FAcMusicLabControls& Controls = Shown.Controls;
	NowPlaying->SetText(FText::Format(LOCTEXT("NowPlaying", "{0} / Tension {1}%"), MusicBiomeLabel(Shown.Biome), FText::AsNumber(FMath::RoundToInt(Shown.Danger * 100.0f))));
	Phrase->SetText(Shown.bActive ? FText::Format(LOCTEXT("Phrase", "{0} / Bar {1} of {2}"), MusicPhraseLabel(Shown.Diagnostics.Phrase),
		FText::AsNumber(Shown.Diagnostics.PhraseBar + 1), FText::AsNumber(Shown.Diagnostics.PhraseBar + Shown.Diagnostics.PhraseBarsRemaining)) : LOCTEXT("Stopped", "Music is stopped"));
	TArray<FString> PlayingLayers;
	if (Shown.Diagnostics.AmbientVoices > 0) { PlayingLayers.Add(LOCTEXT("Landscape", "Landscape").ToString()); }
	if (Shown.Diagnostics.CreatureVoices > 0) { PlayingLayers.Add(LOCTEXT("Creatures", "Creatures").ToString()); }
	if (Shown.Diagnostics.DangerVoices > 0) { PlayingLayers.Add(LOCTEXT("Percussion", "Danger percussion").ToString()); }
	if (Shown.Diagnostics.InstrumentVoices > 0) { PlayingLayers.Add(LOCTEXT("YourInstrument", "Your instrument").ToString()); }
	Layers->SetText(PlayingLayers.IsEmpty() ? LOCTEXT("NoLayers", "Layers: Quiet") : FText::Format(LOCTEXT("Layers", "Layers: {0}"), FText::FromString(FString::Join(PlayingLayers, TEXT(", ")))));
	Volume->SetText(FText::Format(LOCTEXT("Volume", "Music volume: {0}% (Settings > Audio)"), FText::AsNumber(FMath::RoundToInt(Shown.MusicVolume * 100.0f))));
	Enabled->SetIsChecked(Controls.bEnabled);
	Preview->SetIsChecked(Controls.bPreview);
	// Setting even the current selection dismisses Slate's open dropdown. Only
	// update changed controls so the periodic diagnostics leave player input alone.
	const FName BiomeKey = MusicChoiceKey(Controls.BiomeOverride);
	if (Biome->GetSelectedKey() != BiomeKey)
	{
		Biome->SetSelectedKey(BiomeKey);
	}
	// External console overrides can be between presets. Keep that exact value visible.
	const int32 Tension = Controls.DangerOverride < 0.0f ? -1 : FMath::RoundToInt(Controls.DangerOverride * 100.0f);
	const FName TensionKey = MusicChoiceKey(Tension);
	if (Danger->GetSelectedKey() != TensionKey && !Danger->SetSelectedKey(TensionKey))
	{
		Danger->SetOptions({{MusicChoiceKey(-1), LOCTEXT("Automatic", "Automatic")}, {MusicChoiceKey(0), LOCTEXT("Calm", "Calm")},
			{MusicChoiceKey(25), LOCTEXT("Watchful", "Watchful")}, {MusicChoiceKey(60), LOCTEXT("Dangerous", "Dangerous")},
			{MusicChoiceKey(100), LOCTEXT("Intense", "Intense")}, {MusicChoiceKey(Tension), FText::Format(LOCTEXT("CustomTension", "Tension {0}%"), FText::AsNumber(Tension))}});
		Danger->SetSelectedKey(MusicChoiceKey(Tension));
	}
	const FName CreatureKey = MusicChoiceKey(Controls.CreatureOverride);
	if (Creature->GetSelectedKey() != CreatureKey)
	{
		Creature->SetSelectedKey(CreatureKey);
	}
	const FName InstrumentKey = MusicChoiceKey(static_cast<int32>(Controls.Instrument));
	if (Instrument->GetSelectedKey() != InstrumentKey)
	{
		Instrument->SetSelectedKey(InstrumentKey);
	}
	// GetValue reads the draft text, so compare the model selection with the last
	// model value shown. Periodic diagnostics must not replace an uncommitted edit.
	const int32 SelectedMelody = Controls.Melody + 1;
	if (LastShownMelody != SelectedMelody)
	{
		LastShownMelody = SelectedMelody;
		Melody->SetValue(SelectedMelody);
	}
	Melody->SetIsEnabled(Controls.Instrument != EAcMusicInstrument::Off);
	UAcTooltipWidget::Apply(Melody, Controls.Instrument == EAcMusicInstrument::Off ? LOCTEXT("ChooseInstrument", "Choose an instrument to change its melody.") : LOCTEXT("MelodyTip", "Choose one of ten melodies."));
	Record->SetLabel(Shown.bRecording ? FText::Format(LOCTEXT("StopRecording", "Stop ({0}s)"), FText::AsNumber(FMath::FloorToInt(Shown.RecordingSeconds)))
		: Shown.bSavingRecording ? LOCTEXT("Saving", "Saving...") : LOCTEXT("Record", "Record"));
	Record->SetIsEnabled(!Shown.bSavingRecording && (Shown.bRecording || Shown.bActive));
	UAcTooltipWidget::Apply(Record, Shown.bSavingRecording ? LOCTEXT("SavingTip", "Wait for the recording to finish saving.")
		: Shown.bActive ? LOCTEXT("RecordTip", "Save up to 60 seconds of music as a WAV file. The saved path appears here.")
		: LOCTEXT("RecordUnavailable", "Play music to start a recording."));
	Chrome->SetStatus(Shown.StatusText);
}

void UAcMusicLabWidget::ApplyControls()
{
	if (UAcMusicDomain* Owner = Domain.Get())
	{
		Owner->ApplyLabControls(State.Controls);
		State = Owner->GetLabState();
	}
	Refresh();
}

void UAcMusicLabWidget::HandleCheck(UAcUiCheckBox& Check, bool bChecked, const FAcUiPayload& Payload)
{
	if (bGalleryPose) { Refresh(); return; }
	if (&Check == Enabled) { State.Controls.bEnabled = bChecked; }
	if (&Check == Preview) { State.Controls.bPreview = bChecked; }
	ApplyControls();
}

void UAcMusicLabWidget::HandleChoice(UAcUiDropdown& Dropdown, FName Key)
{
	if (bGalleryPose) { Refresh(); return; }
	const int32 Value = FCString::Atoi(*Key.ToString());
	if (&Dropdown == Biome) { State.Controls.BiomeOverride = Value; }
	if (&Dropdown == Danger) { State.Controls.DangerOverride = Value < 0 ? -1.0f : Value / 100.0f; }
	if (&Dropdown == Creature) { State.Controls.CreatureOverride = Value; }
	if (&Dropdown == Instrument) { State.Controls.Instrument = static_cast<EAcMusicInstrument>(Value); }
	ApplyControls();
}

void UAcMusicLabWidget::HandleMelody(UAcUiStepper& Stepper, int32 Value)
{
	if (bGalleryPose) { Refresh(); return; }
	State.Controls.Melody = Value - 1;
	ApplyControls();
}

void UAcMusicLabWidget::HandleRestore(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	if (bGalleryPose) { return; }
	LastShownMelody = INDEX_NONE;
	if (UAcMusicDomain* Owner = Domain.Get())
	{
		Owner->ResetLabControls();
		State = Owner->GetLabState();
	}
	else
	{
		State.Controls = FAcMusicLabControls{};
	}
	Refresh();
}

void UAcMusicLabWidget::HandleRecord(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	if (bGalleryPose) { return; }
	if (UAcMusicDomain* Owner = Domain.Get())
	{
		Owner->SetRecording(!State.bRecording);
		ShowState(Owner->GetLabState());
	}
}

bool UAcMusicLabWidget::ShowGalleryPose(FName Pose)
{
	if (Pose == TEXT("clear"))
	{
		bGalleryPose = false;
		LastShownMelody = INDEX_NONE;
		Refresh();
		return true;
	}
	if (Pose != TEXT("automatic") && Pose != TEXT("audition") && Pose != TEXT("quiet") && Pose != TEXT("disabled") && Pose != TEXT("recording") && Pose != TEXT("saving") && Pose != TEXT("unavailable"))
	{
		return false;
	}
	GalleryState = FAcMusicLabState{};
	LastShownMelody = INDEX_NONE;
	GalleryState.bActive = true;
	GalleryState.bSourceAvailable = true;
	GalleryState.PresentationGain = 1.0f;
	GalleryState.Diagnostics.AmbientVoices = 3;
	GalleryState.StatusText = LOCTEXT("GalleryAutomatic", "Following your surroundings");
	if (Pose == TEXT("audition"))
	{
		GalleryState.Controls.bPreview = true;
		GalleryState.Controls.BiomeOverride = 2;
		GalleryState.Controls.DangerOverride = 0.6f;
		GalleryState.Controls.CreatureOverride = 1;
		GalleryState.Controls.Instrument = EAcMusicInstrument::Lute;
		GalleryState.Controls.Melody = 3;
		GalleryState.Biome = EAcMusicBiome::Desert;
		GalleryState.Danger = 0.6f;
		GalleryState.Diagnostics.Phrase = EAcMusicPhrase::Development;
		GalleryState.Diagnostics.PhraseBar = 2;
		GalleryState.Diagnostics.PhraseBarsRemaining = 6;
		GalleryState.Diagnostics.CreatureVoices = 1;
		GalleryState.Diagnostics.DangerVoices = 2;
		GalleryState.Diagnostics.InstrumentVoices = 1;
		GalleryState.StatusText = LOCTEXT("GalleryAudition", "Auditioning your chosen mood");
	}
	if (Pose == TEXT("quiet"))
	{
		GalleryState.Biome = EAcMusicBiome::Snow;
		GalleryState.Diagnostics.AmbientVoices = 0;
		GalleryState.Diagnostics.Phrase = EAcMusicPhrase::Rest;
		GalleryState.Diagnostics.PhraseBarsRemaining = 8;
		GalleryState.StatusText = LOCTEXT("GalleryQuiet", "A quiet passage; music will return");
	}
	if (Pose == TEXT("disabled") || Pose == TEXT("unavailable"))
	{
		GalleryState.bActive = false;
		GalleryState.Diagnostics.AmbientVoices = 0;
		GalleryState.Controls.bEnabled = Pose != TEXT("disabled");
		GalleryState.bSourceAvailable = false;
		GalleryState.StatusText = Pose == TEXT("disabled") ? LOCTEXT("GalleryDisabled", "Music is turned off") : LOCTEXT("GalleryUnavailable", "Enter the world to hear music");
	}
	if (Pose == TEXT("recording"))
	{
		GalleryState.bRecording = true;
		GalleryState.RecordingSeconds = 18.0f;
		GalleryState.StatusText = LOCTEXT("GalleryRecording", "Recording music; stops automatically after 60 seconds");
	}
	if (Pose == TEXT("saving"))
	{
		GalleryState.bSavingRecording = true;
		GalleryState.StatusText = LOCTEXT("GallerySaving", "Saving your recording...");
	}
	bGalleryPose = true;
	Refresh();
	return true;
}

static FAutoConsoleCommandWithWorldAndArgs MusicLabPoseCommand(
	TEXT("ac.music.Lab.Pose"), TEXT("Show a synthetic Music lab gallery state; clear restores the live display."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World)
	{
		if (World && Arguments.Num() == 1)
		{
			if (UAcMusicLabWidget* Window = Cast<UAcMusicLabWidget>(AcUiPanels::FindLiveSurface(*World, TEXT("MusicLab"))))
			{
				Window->ShowGalleryPose(FName(*Arguments[0]));
			}
		}
	}));

#undef LOCTEXT_NAMESPACE
