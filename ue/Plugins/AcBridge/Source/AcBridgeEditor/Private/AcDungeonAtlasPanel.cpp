#include "AcDungeonAtlasPanel.h"

#include "AcBridgeEditorModuleInternal.h"
#include "AcDungeonAtlas.h"
#include "Async/Async.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "AcDungeonAtlasPanel"

static const FName GAcDungeonAtlasTabName(TEXT("AcDungeonAtlas"));
static const FName GAtlasColumnNumber(TEXT("Number"));
static const FName GAtlasColumnOutcome(TEXT("Outcome"));
static const FName GAtlasColumnLighting(TEXT("Lighting"));
static const FName GAtlasColumnReview(TEXT("Review"));
static const FName GAtlasColumnShape(TEXT("Shape"));
static const FName GAtlasColumnCells(TEXT("Cells"));
static const FName GAtlasColumnContext(TEXT("Context"));
static const FName GAtlasColumnKits(TEXT("Kits"));

namespace
{
/** One background Python run (the audit or the stop builder); the panel polls it on its tick. */
struct FAtlasJob
{
	FCriticalSection Mutex;
	bool bComplete = false;
	bool bStarted = false;
	int32 ReturnCode = -1;
	FString StdOut;
	FString StdErr;
};

enum class EAtlasJob : uint8
{
	None,
	Audit,
	Stops,
	Mark,
};

/** One stop in the list, by its index in the atlas (AcDungeonAtlas::FindStop). */
class SAcAtlasStopRow final : public SMultiColumnTableRow<TSharedPtr<int32>>
{
public:
	SLATE_BEGIN_ARGS(SAcAtlasStopRow) {}
	SLATE_ARGUMENT(int32, Index)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Owner)
	{
		Index = InArgs._Index;
		SMultiColumnTableRow<TSharedPtr<int32>>::Construct(FSuperRowType::FArguments(), Owner);
	}

	TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
	{
		const AcDungeonAtlas::FStop* Found = AcDungeonAtlas::FindStop(Index);
		if (!Found)
		{
			return SNullWidget::NullWidget;
		}
		const AcDungeonAtlas::FStop& Stop = *Found;
		FString Text;
		if (Column == GAtlasColumnNumber) { Text = FString::FromInt(Index + 1); }
		else if (Column == GAtlasColumnOutcome) { Text = Stop.Outcome; }
		else if (Column == GAtlasColumnLighting) { Text = Stop.Lighting; }
		else if (Column == GAtlasColumnReview) { Text = Stop.Review; }
		else if (Column == GAtlasColumnShape) { Text = Stop.Shape + (Stop.Scope == TEXT("in set") ? TEXT("") : TEXT(" (shared)")); }
		else if (Column == GAtlasColumnCells) { Text = FString::Printf(TEXT("%d in %d"), Stop.Cells, Stop.Landblocks); }
		else if (Column == GAtlasColumnContext) { Text = FString::FromInt(Stop.ContextCells); }
		else if (Column == GAtlasColumnKits) { Text = Stop.Kits.IsEmpty() ? FString(TEXT("none")) : Stop.Kits; }
		const int32 RowIndex = Index;
		return SNew(SBox).Padding(FMargin(4.0f, 1.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([RowIndex, Column, Label = FText::FromString(Text)]
				{
					if (Column == GAtlasColumnReview)
					{
						const AcDungeonAtlas::FStop* Row = AcDungeonAtlas::FindStop(RowIndex);
						return Row ? FText::FromString(Row->Review) : FText::GetEmpty();
					}
					return Label;
				})
				.ToolTipText_Lambda([RowIndex]
				{
					const AcDungeonAtlas::FStop* Row = AcDungeonAtlas::FindStop(RowIndex);
					return Row ? FText::FromString(FString::Join(Row->Lines, LINE_TERMINATOR)) : FText::GetEmpty();
				})
				// The stop the character was last sent to.
				.ColorAndOpacity_Lambda([RowIndex]
				{
					return AcDungeonAtlas::GetCurrent() == RowIndex ? FSlateColor(FLinearColor(1.0f, 0.82f, 0.45f)) : FSlateColor::UseForeground();
				})
			];
	}

private:
	int32 Index = INDEX_NONE;
};

class SAcDungeonAtlasPanel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcDungeonAtlasPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SetKinds = {MakeShared<FString>(TEXT("cells")), MakeShared<FString>(TEXT("tileset")), MakeShared<FString>(TEXT("surfaces"))};
		SetKind = SetKinds[0];
		ListReports();
		SyncStops();

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6.0f)
			[
				MakeSection(LOCTEXT("AuditTitle", "Audit a finish set"), MakeAuditControls())
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.0f, 0.0f)
			[
				MakeSection(LOCTEXT("StopsTitle", "Atlas stops"), MakeStopControls())
			]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(6.0f)
			[
				SNew(SSplitter).Orientation(Orient_Vertical)
				+ SSplitter::Slot().Value(0.72f)
				[
					SAssignNew(StopList, SListView<TSharedPtr<int32>>)
					.ListItemsSource(&StopItems)
					.SelectionMode(ESelectionMode::Multi)
					.OnGenerateRow(this, &SAcDungeonAtlasPanel::MakeStopRow)
					.OnMouseButtonDoubleClick_Lambda([this](TSharedPtr<int32> Item) { if (Item) { Visit(*Item); } })
					.HeaderRow
					(
						SNew(SHeaderRow)
						+ SHeaderRow::Column(GAtlasColumnNumber).DefaultLabel(LOCTEXT("ColNumber", "#")).FixedWidth(40.0f)
							.DefaultTooltip(LOCTEXT("ColNumberTip", "The stop's number: most frequent family first, then its largest context."))
						+ SHeaderRow::Column(GAtlasColumnOutcome).DefaultLabel(LOCTEXT("ColOutcome", "Outcome")).FillWidth(0.8f)
							.DefaultTooltip(LOCTEXT("ColOutcomeTip", "What the game did with this context's built cell: dressed (a kit added pieces, restyled a surface or replaced the shell), partial (dressed, but the named floor, walls or ceiling are uncovered: native where retail shows, missing where a replacement leaves them out) or native (none of these; lighting is its own column)."))
						+ SHeaderRow::Column(GAtlasColumnLighting).DefaultLabel(LOCTEXT("ColLighting", "Lighting")).FillWidth(1.6f)
							.DefaultTooltip(LOCTEXT("ColLightingTip", "How the built cell is lit: lit, covered by a nearby light, lit by its room (visible lights in the room's other cells met its minimum), in a neighbour's rule reach, or dark (with the reason when a room placed slots that stayed dark)."))
						+ SHeaderRow::Column(GAtlasColumnReview).DefaultLabel(LOCTEXT("ColReview", "Review")).FillWidth(0.9f)
							.DefaultTooltip(LOCTEXT("ColReviewTip", "The context's review mark: agent fit / agent lit (an agent finished it; it waits for you), approved, intentional (kept as it is, with a reason), or changed since approval (a re-check measured something other than what you closed)."))
						+ SHeaderRow::Column(GAtlasColumnShape).DefaultLabel(LOCTEXT("ColShape", "Shape")).FillWidth(1.0f)
							.DefaultTooltip(LOCTEXT("ColShapeTip", "The cell's shape key. (shared) marks a family that also draws finishes outside the chosen set."))
						+ SHeaderRow::Column(GAtlasColumnCells).DefaultLabel(LOCTEXT("ColCells", "Cells / landblocks")).FillWidth(0.9f)
							.DefaultTooltip(LOCTEXT("ColCellsTip", "The whole family: every installed cell of this shape wearing these finishes, and how many landblocks they are in."))
						+ SHeaderRow::Column(GAtlasColumnContext).DefaultLabel(LOCTEXT("ColContext", "Context")).FillWidth(0.6f)
							.DefaultTooltip(LOCTEXT("ColContextTip", "How many of the family's cells share this stop's surroundings: the same shapes and finishes through the same openings. This stop's cell stands for them; kits that read their neighbours can treat other contexts differently."))
						+ SHeaderRow::Column(GAtlasColumnKits).DefaultLabel(LOCTEXT("ColKits", "Kits")).FillWidth(1.4f)
							.DefaultTooltip(LOCTEXT("ColKitsTip", "The kits whose pieces or materials the built cell drew, by their art folder (or generated family)."))
					)
				]
				+ SSplitter::Slot().Value(0.28f)
				[
					SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().FillHeight(1.0f)
						[
							SNew(SScrollBox)
							+ SScrollBox::Slot()
							[
								SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return DetailText(); })
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
						[
							MakeReviewControls()
						]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.0f, 0.0f, 6.0f, 6.0f)
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Status); })
			]
		];
	}

	void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override
	{
		SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
		PollJob();
		// Stops the command line wrote, or a stop the console visited, show here too.
		if (CurrentTime >= NextSync)
		{
			NextSync = CurrentTime + 1.0;
			SyncStops();
			if (Running == EAtlasJob::Audit)
			{
				AuditProgress = ReadAuditProgress();
			}
			if (bFollow && CanVisit() && StopList->GetNumItemsSelected() <= 1)
			{
				FindMyCell(false);
			}
			// A visit that landed elsewhere says so once.
			if (AcDungeonAtlas::GetArrivalNote() != ShownArrivalNote)
			{
				ShownArrivalNote = AcDungeonAtlas::GetArrivalNote();
				if (!ShownArrivalNote.IsEmpty()) { Status = ShownArrivalNote; }
			}
		}
	}

private:
	static TSharedRef<SWidget> MakeSection(const FText& Title, const TSharedRef<SWidget>& Body)
	{
		return SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					SNew(STextBlock).Text(Title).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				]
				+ SVerticalBox::Slot().AutoHeight()[Body]
			];
	}

	static TSharedRef<SWidget> Labelled(const FText& Label, const TSharedRef<SWidget>& Widget)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)[SNew(STextBlock).Text(Label)]
			+ SHorizontalBox::Slot().AutoWidth()[Widget];
	}

	TSharedRef<SWidget> MakeAuditControls()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SComboBox<TSharedPtr<FString>>)
					.OptionsSource(&SetKinds)
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(*Item)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { if (Item) { SetKind = Item; } })
					.InitiallySelectedItem(SetKind)
					.ToolTipText(LOCTEXT("SetKindTip", "cells: the finishes these cells draw (a room, its roof, a passage); tileset: a class of tools/music/interior_tilesets.json; surfaces: 0x08 ids"))
					[
						SNew(STextBlock).Text_Lambda([this] { return FText::FromString(SetKind ? *SetKind : FString()); })
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SEditableTextBox)
					.HintText(LOCTEXT("SetHint", "0x019E0114,0x019E0115,0x001E0106,0x001E0103"))
					.Text_Lambda([this] { return FText::FromString(SetText); })
					.OnTextChanged_Lambda([this](const FText& Text) { SetText = Text.ToString(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					Labelled(LOCTEXT("Contexts", "Contexts per family"),
						SNew(SSpinBox<int32>).MinValue(1).MaxValue(50).MinDesiredWidth(50.0f)
						.Value_Lambda([this] { return Contexts; }).OnValueChanged_Lambda([this](int32 Value) { Contexts = Value; }))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					Labelled(LOCTEXT("Limit", "Cells in all"),
						SNew(SSpinBox<int32>).MinValue(1).MaxValue(5000).MinDesiredWidth(60.0f)
						.Value_Lambda([this] { return Limit; }).OnValueChanged_Lambda([this](int32 Value) { Limit = Value; }))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("RunAudit", "Run audit"))
					.ToolTipText(LOCTEXT("RunAuditTip", "Build one cell per context of the set through the running game and write a report (a few minutes; needs Play in Editor in world). The stops are built from it when it finishes."))
					.IsEnabled_Lambda([this] { return Running == EAtlasJob::None && GEditor && GEditor->PlayWorld && !SetText.TrimStartAndEnd().IsEmpty(); })
					.OnClicked_Lambda([this] { RunAudit(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("CancelAudit", "Cancel"))
					.IsEnabled_Lambda([this] { return Running == EAtlasJob::Audit; })
					.OnClicked_Lambda([this] { CancelAudit(); return FReply::Handled(); })
				]
			];
	}

	TSharedRef<SWidget> MakeFilter(const FText& Label, bool& bValue, const FText& Tip)
	{
		bool* Value = &bValue;
		return SNew(SCheckBox)
			.IsChecked_Lambda([Value] { return *Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Value](ECheckBoxState State) { *Value = State == ECheckBoxState::Checked; })
			.ToolTipText(Tip)
			[
				SNew(STextBlock).Text(Label)
			];
	}

	TSharedRef<SWidget> MakeStopControls()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SAssignNew(ReportCombo, SComboBox<TSharedPtr<FString>>)
					.OptionsSource(&Reports)
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(ReportLabel(*Item))); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { if (Item) { Report = *Item; } })
					[
						SNew(STextBlock).Text_Lambda([this]
						{
							return Report.IsEmpty() ? LOCTEXT("NoReport", "No report: run an audit") : FText::FromString(ReportLabel(Report));
						})
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("RefreshReports", "Refresh"))
					.OnClicked_Lambda([this] { ListReports(); return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(0.0f, 4.0f))
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("Recheck", "Re-check open"))
					.ToolTipText(LOCTEXT("RecheckTip", "Audit the chosen report's set again: rebuild its native, dark, unsettled and unbuilt contexts and any row built before a change to the dungeon kits, recipes, light rules or AcBridge code; carry the rest. Builds the stops when it finishes."))
					.IsEnabled_Lambda([this] { return Running == EAtlasJob::None && GEditor && GEditor->PlayWorld && IsFinishedReport(Report); })
					.OnClicked_Lambda([this] { RecheckReport(); return FReply::Handled(); })
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 12.0f, 0.0f).VAlign(VAlign_Center)
				[
					MakeFilter(LOCTEXT("OpenOnly", "Open only"), bOpenOnly,
						LOCTEXT("OpenOnlyTip", "Re-check only the open contexts: carry every closed row, even one built before a change. Quick, mid-fitting."))
				]
				+ SWrapBox::Slot()
				[
					SNew(SButton).Text(LOCTEXT("Resume", "Resume"))
					.ToolTipText(LOCTEXT("ResumeTip", "Finish a run that stopped (Play in Editor ended, the editor closed, Cancel): build only what it had not built."))
					.IsEnabled_Lambda([this] { return Running == EAtlasJob::None && GEditor && GEditor->PlayWorld && !Report.IsEmpty() && !IsFinishedReport(Report); })
					.OnClicked_Lambda([this] { ResumeReport(); return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(0.0f, 4.0f))
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("Native", "Native"), bNative, LOCTEXT("NativeTip", "Contexts nothing dresses"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("Partial", "Partial"), bPartial, LOCTEXT("PartialTip", "Dressed contexts that leave a floor, walls or ceiling uncovered (retail showing, or missing from a replacement model)"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("Dark", "Dark"), bDark, LOCTEXT("DarkTip", "Dressed contexts that nothing lights"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("Mixed", "Mixed"), bMixed, LOCTEXT("MixedTip", "Every context of a family dressed in one context and native in another"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("NeedsReview", "Needs review"), bNeedsReview, LOCTEXT("NeedsReviewTip", "Contexts an agent marked fit or lit, and closed ones a re-check measured as changed since approval, whatever their outcome"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("Dressed", "Dressed"), bDressed, LOCTEXT("DressedTip", "Every dressed context, to review the fits"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ServerDoors", "Server doors"), bServer, LOCTEXT("ServerDoorsTip", "Server-spawned doors the audit found keeping their retail art in a fitted room (server.csv): fit them, or keep them with Intentional"))]
				+ SWrapBox::Slot()
				[MakeFilter(LOCTEXT("Shared", "Shared finishes"), bShared, LOCTEXT("SharedTip", "Include families that also draw finishes outside the chosen set"))]
			]
			// Which of the stops those filters pick to keep, by the state the Review column shows.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(0.0f, 4.0f))
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(LOCTEXT("ReviewFilter", "Review:"))
					.ToolTipText(LOCTEXT("ReviewFilterTip", "Keep only the stops whose Review column reads one of the ticked states. Untick Approved to hide what you already approved."))
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewUnmarked", "Unmarked"), bReviewUnmarked, LOCTEXT("ReviewUnmarkedTip", "Contexts nobody has marked"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewAgentFit", "Agent fit"), bReviewAgentFit, LOCTEXT("ReviewAgentFitTip", "An agent finished fitting it (agent fit)"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewAgentLit", "Agent lit"), bReviewAgentLit, LOCTEXT("ReviewAgentLitTip", "An agent finished lighting it (agent lit)"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewAgentFitLit", "Agent fit, lit"), bReviewAgentFitLit, LOCTEXT("ReviewAgentFitLitTip", "An agent finished fitting and lighting it (agent fit, lit)"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewApproved", "Approved"), bReviewApproved, LOCTEXT("ReviewApprovedTip", "Contexts you approved that still measure what you approved"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewIntentional", "Intentional"), bReviewIntentional, LOCTEXT("ReviewIntentionalTip", "Contexts you keep as they are, with a reason"))]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 16.0f, 0.0f)
				[MakeFilter(LOCTEXT("ReviewChanged", "Changed since approval"), bReviewChanged, LOCTEXT("ReviewChangedTip", "Contexts you closed that a re-check measured as something else"))]
				+ SWrapBox::Slot()
				[
					SNew(SButton).Text(LOCTEXT("BuildStops", "Build stops"))
					.ToolTipText(LOCTEXT("BuildStopsTip", "Turn the chosen report into atlas stops with these filters. It reads the saved review marks, so it needs no new audit."))
					.IsEnabled_Lambda([this] { return Running == EAtlasJob::None && !Report.IsEmpty() && HasFilters(); })
					.OnClicked_Lambda([this] { BuildStops(); return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(0.0f, 4.0f))
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[MakeStep(LOCTEXT("Prev", "Prev"), -1)]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[MakeStep(LOCTEXT("Next", "Next"), 1)]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("GoSelected", "Go to selected"))
					.ToolTipText(LOCTEXT("GoSelectedTip", "Teleport to the selected stop (or double-click a row)."))
					.IsEnabled_Lambda([this] { return CanVisit() && StopList.IsValid() && StopList->GetNumItemsSelected() == 1; })
					.OnClicked_Lambda([this]
					{
						const TArray<TSharedPtr<int32>> Selected = StopList->GetSelectedItems();
						if (!Selected.IsEmpty() && Selected[0]) { Visit(*Selected[0]); }
						return FReply::Handled();
					})
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("Here", "Back to current"))
					.IsEnabled_Lambda([this] { return CanVisit() && AcDungeonAtlas::GetCurrent() != INDEX_NONE; })
					.OnClicked_Lambda([this] { Visit(AcDungeonAtlas::GetCurrent()); return FReply::Handled(); })
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("HideLabel", "Hide label"))
					.OnClicked_Lambda([] { AcDungeonAtlas::HideOverlay(); return FReply::Handled(); })
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f).VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("HighlightStopTip", "Outline the visited cell in cyan, including when you stand in a neighboring cell to see it."))
					.IsChecked_Lambda([]
					{
						const IConsoleVariable* Highlight = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DungeonAtlas.Highlight"));
						return Highlight && Highlight->GetInt() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([](ECheckBoxState State)
					{
						if (IConsoleVariable* Highlight = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DungeonAtlas.Highlight")))
						{
							Highlight->Set(State == ECheckBoxState::Checked ? 1 : 0, ECVF_SetByConsole);
						}
					})
					[SNew(STextBlock).Text(LOCTEXT("HighlightStop", "Highlight stop"))]
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 8.0f, 0.0f).VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("FastTravelTip", "Show each stop as soon as it has streamed, with no portal space, and cut the client's own portal timers so the character can move straight away."))
					.IsChecked_Lambda([]
					{
						const IConsoleVariable* Fast = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DungeonAtlas.FastTravel"));
						return Fast && Fast->GetInt() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([](ECheckBoxState State)
					{
						if (IConsoleVariable* Fast = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DungeonAtlas.FastTravel")))
						{
							Fast->Set(State == ECheckBoxState::Checked ? 1 : 0, ECVF_SetByConsole);
						}
					})
					[SNew(STextBlock).Text(LOCTEXT("FastTravel", "Fast travel"))]
				]
				+ SWrapBox::Slot().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("FindMyCell", "Find my cell"))
					.ToolTipText(LOCTEXT("FindMyCellTip", "Select the stop for the cell you stand in: its own stop, else the largest context of its family."))
					.IsEnabled_Lambda([this] { return CanVisit(); })
					.OnClicked_Lambda([this] { FindMyCell(true); return FReply::Handled(); })
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					MakeFilter(LOCTEXT("Follow", "Follow"), bFollow,
						LOCTEXT("FollowTip", "Keep selecting the stop for the cell you stand in as you walk."))
				]
			];
	}

	/** Review the selected stop's context: approve it, keep it as it is (with a reason), or clear its mark. */
	TSharedRef<SWidget> MakeReviewControls()
	{
		const auto CanMark = [this] { return Running == EAtlasJob::None && AcDungeonAtlas::FindStop(SelectedIndex()) != nullptr; };
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SButton).Text_Lambda([this]
				{
					const int32 Count = StopList.IsValid() ? StopList->GetNumItemsSelected() : 0;
					return Count > 1 ? FText::Format(LOCTEXT("ApproveCount", "Approve {0}"), Count) : LOCTEXT("Approve", "Approve");
				})
				.ToolTipText(LOCTEXT("ApproveTip", "Ctrl-click individual stops or Shift-click a range. Build stops reapplies the filters after review."))
				.IsEnabled_Lambda([this] { return Running == EAtlasJob::None && StopList.IsValid() && StopList->GetNumItemsSelected() > 0; })
				.OnClicked_Lambda([this] { Mark(TEXT("approved")); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SButton).Text(LOCTEXT("Intentional", "Intentional"))
				.ToolTipText(LOCTEXT("IntentionalTip", "Keep the selected context as it is (native, partial or dark) on purpose. Needs a reason."))
				.IsEnabled_Lambda([this, CanMark] { return CanMark() && !Reason.TrimStartAndEnd().IsEmpty(); })
				.OnClicked_Lambda([this] { Mark(TEXT("intentional")); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SButton).Text(LOCTEXT("ClearMark", "Clear"))
				.ToolTipText(LOCTEXT("ClearMarkTip", "Remove the selected context's mark: it reads as the audit measures it."))
				.IsEnabled_Lambda(CanMark)
				.OnClicked_Lambda([this] { Mark(TEXT("clear")); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("ReasonHint", "Reason (for Intentional): a retail ceiling the look keeps, darkness on purpose..."))
				.Text_Lambda([this] { return FText::FromString(Reason); })
				.OnTextChanged_Lambda([this](const FText& Text) { Reason = Text.ToString(); })
			];
	}

	int32 SelectedIndex() const
	{
		const TArray<TSharedPtr<int32>> Selected = StopList.IsValid() ? StopList->GetSelectedItems() : TArray<TSharedPtr<int32>>();
		return Selected.Num() == 1 && Selected[0] ? *Selected[0] : INDEX_NONE;
	}

	void Mark(const TCHAR* What)
	{
		TArray<FString> Cells;
		for (const TSharedPtr<int32>& Index : StopList->GetSelectedItems())
		{
			const AcDungeonAtlas::FStop* Stop = Index ? AcDungeonAtlas::FindStop(*Index) : nullptr;
			if (!Stop) { return; }
			// A server object's stop is marked by its key: two doors can stand in one cell.
			Cells.Add(Stop->ProbeKey.StartsWith(TEXT("server:")) ? Stop->ProbeKey : Stop->Cell);
		}
		if (Cells.IsEmpty() || (Cells.Num() > 1 && FCString::Strcmp(What, TEXT("approved")) != 0))
		{
			return;
		}
		// One argument to the tool: quotes and backslashes would end it early.
		const FString Why = Reason.TrimStartAndEnd().Replace(TEXT("\""), TEXT("'")).Replace(TEXT("\\"), TEXT("/"));
		const FString ReasonArgument = FCString::Strcmp(What, TEXT("intentional")) == 0
			? FString::Printf(TEXT(" --reason \"%s\""), *Why) : FString();
		FString SelectionFile;
		FString Argument = Cells[0];
		if (Cells.Num() > 1)
		{
			SelectionFile = FPaths::CreateTempFilename(*FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()), TEXT("AtlasSelection"));
			if (!FFileHelper::SaveStringArrayToFile(Cells, *SelectionFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				Status = TEXT("Could not write the selected stops.");
				return;
			}
			Argument = TEXT("@") + SelectionFile;
		}
		const FString Params = FString::Printf(TEXT("-B -m tools.world_art.coverage_status mark \"%s\" \"%s\" %s --by panel%s"),
			*AcDungeonAtlas::GetReport(), *Argument, What, *ReasonArgument);
		Start(EAtlasJob::Mark, Params, TEXT("Saving review marks..."), SelectionFile);
	}

	/** Select (without teleporting) the stop for the player's cell; bReport says so even when it is unchanged. */
	void FindMyCell(bool bReport)
	{
		FString Description;
		const int32 Index = AcDungeonAtlas::FindStopForPlayer(GEditor ? GEditor->PlayWorld : nullptr, Description);
		if (Description == Followed && !bReport)
		{
			return;
		}
		Followed = Description;
		Status = Description;
		if (StopItems.IsValidIndex(Index))
		{
			StopList->SetSelection(StopItems[Index]);
			StopList->RequestScrollIntoView(StopItems[Index]);
		}
	}

	TSharedRef<SWidget> MakeStep(const FText& Label, int32 Step)
	{
		return SNew(SButton).Text(Label)
			.IsEnabled_Lambda([this] { return CanVisit(); })
			.OnClicked_Lambda([this, Step]
			{
				const int32 Current = AcDungeonAtlas::GetCurrent();
				Visit(Current == INDEX_NONE ? (Step > 0 ? 0 : -1) : Current + Step);
				return FReply::Handled();
			});
	}

	TSharedRef<ITableRow> MakeStopRow(TSharedPtr<int32> Item, const TSharedRef<STableViewBase>& Owner)
	{
		return SNew(SAcAtlasStopRow, Owner).Index(Item ? *Item : INDEX_NONE);
	}

	bool CanVisit() const
	{
		return GEditor && GEditor->PlayWorld && AcDungeonAtlas::GetStopCount() > 0;
	}

	void Visit(int32 Index)
	{
		FString Command;
		FString Error;
		if (AcDungeonAtlas::Visit(GEditor ? GEditor->PlayWorld : nullptr, Index, Command, Error))
		{
			const int32 Current = AcDungeonAtlas::GetCurrent();
			Status = FString::Printf(TEXT("Stop %d of %d: %s"), Current + 1, AcDungeonAtlas::GetStopCount(), *Command);
			if (StopItems.IsValidIndex(Current))
			{
				StopList->SetSelection(StopItems[Current]);
				StopList->RequestScrollIntoView(StopItems[Current]);
			}
		}
		else
		{
			Status = Error;
		}
	}

	FText DetailText() const
	{
		if (StopList.IsValid() && StopList->GetNumItemsSelected() > 1)
		{
			return FText::Format(LOCTEXT("SelectedStops", "{0} stops selected."), StopList->GetNumItemsSelected());
		}
		const int32 Selected = SelectedIndex();
		const AcDungeonAtlas::FStop* Stop = AcDungeonAtlas::FindStop(Selected != INDEX_NONE ? Selected : AcDungeonAtlas::GetCurrent());
		if (!Stop)
		{
			const int32 Count = AcDungeonAtlas::GetStopCount();
			if (Count == 0 && !AcDungeonAtlas::GetReport().IsEmpty())
			{
				return LOCTEXT("NoMatchingStops", "No stops match the current filters.");
			}
			return Count == 0 ? LOCTEXT("NoStops", "No stops yet: choose a report and build them, or run an audit.")
				: FText::Format(LOCTEXT("StopCount", "{0} stops from {1}. Double-click a row to go there."),
					Count, FText::FromString(AcDungeonAtlas::GetReport()));
		}
		return FText::FromString(FString::Join(Stop->Lines, LINE_TERMINATOR) + LINE_TERMINATOR + TEXT("Drawn: ") + Stop->Drawn);
	}

	/** Mirror the shared stops into the list when they changed (a new file, or a fresh load). */
	void SyncStops()
	{
		FString Error;
		AcDungeonAtlas::LoadIfChanged(Error);
		if (AcDungeonAtlas::GetGeneration() == SeenGeneration)
		{
			return;
		}
		SeenGeneration = AcDungeonAtlas::GetGeneration();
		// The picker follows the stops: they may come from the command line or another report.
		if (!AcDungeonAtlas::GetReport().IsEmpty())
		{
			Report = AcDungeonAtlas::GetReport();
		}
		// New items: the list builds fresh rows for the new stops.
		StopItems.Reset();
		for (int32 Index = 0; Index < AcDungeonAtlas::GetStopCount(); ++Index) { StopItems.Add(MakeShared<int32>(Index)); }
		if (StopList.IsValid()) { StopList->RequestListRefresh(); }
	}

	void ListReports()
	{
		Reports.Reset();
		const FString Root = AcBridgeEditorModulePrivate::RepoRoot() / TEXT("out/dungeon-coverage");
		TArray<FString> Folders;
		IFileManager::Get().FindFiles(Folders, *(Root / TEXT("*")), false, true);
		TArray<TPair<FDateTime, FString>> Dated;
		for (const FString& Folder : Folders)
		{
			const FString Summary = Root / Folder / TEXT("summary.md");
			const FString Run = Root / Folder / TEXT("run.json");
			if (IFileManager::Get().FileExists(*Summary))
			{
				Dated.Emplace(IFileManager::Get().GetTimeStamp(*Summary), Root / Folder);
			}
			else if (IFileManager::Get().FileExists(*Run))
			{
				Dated.Emplace(IFileManager::Get().GetTimeStamp(*Run), Root / Folder);
			}
		}
		// Newest first: the report just written leads.
		Dated.Sort([](const TPair<FDateTime, FString>& A, const TPair<FDateTime, FString>& B) { return A.Key > B.Key; });
		for (const TPair<FDateTime, FString>& Each : Dated) { Reports.Add(MakeShared<FString>(Each.Value)); }
		if (Report.IsEmpty() && !Reports.IsEmpty()) { Report = *Reports[0]; }
		if (ReportCombo.IsValid()) { ReportCombo->RefreshOptions(); }
	}

	FString Shows() const
	{
		TArray<FString> Names;
		if (bNative) { Names.Add(TEXT("native")); }
		if (bPartial) { Names.Add(TEXT("partial")); }
		if (bDark) { Names.Add(TEXT("dark")); }
		if (bMixed) { Names.Add(TEXT("mixed")); }
		if (bNeedsReview) { Names.Add(TEXT("review")); Names.Add(TEXT("changed")); }
		if (bDressed) { Names.Add(TEXT("dressed")); }
		if (bServer) { Names.Add(TEXT("server")); }
		return FString::Join(Names, TEXT(","));
	}

	/** The Review filter, as tools.world_art.dungeon_atlas --review names its states. */
	FString Reviews() const
	{
		TArray<FString> Names;
		if (bReviewUnmarked) { Names.Add(TEXT("unmarked")); }
		if (bReviewAgentFit) { Names.Add(TEXT("agent-fit")); }
		if (bReviewAgentLit) { Names.Add(TEXT("agent-lit")); }
		if (bReviewAgentFitLit) { Names.Add(TEXT("agent-fit-lit")); }
		if (bReviewApproved) { Names.Add(TEXT("approved")); }
		if (bReviewIntentional) { Names.Add(TEXT("intentional")); }
		if (bReviewChanged) { Names.Add(TEXT("changed")); }
		return FString::Join(Names, TEXT(","));
	}

	bool HasFilters() const
	{
		return !Shows().IsEmpty() && !Reviews().IsEmpty();
	}

	void RunAudit()
	{
		// The set goes to the tool as one argument; ids and class names hold no quotes or spaces.
		const FString Set = SetText.Replace(TEXT(" "), TEXT("")).Replace(TEXT("\""), TEXT(""));
		const FString Kind = !SetKind || *SetKind == TEXT("cells") ? FString(TEXT("cell")) : *SetKind;
		const FString Params = FString::Printf(TEXT("-B -m tools.world_art.audit_dungeon_coverage --%s %s --contexts %d --limit %d"),
			*Kind, *Set, Contexts, Limit);
		Start(EAtlasJob::Audit, Params, TEXT("Auditing the set: building its cells in the running game..."));
	}

	static bool IsFinishedReport(const FString& Folder)
	{
		return !Folder.IsEmpty() && IFileManager::Get().FileExists(*(Folder / TEXT("summary.md")));
	}

	static FString ReportLabel(const FString& Folder)
	{
		return FPaths::GetCleanFilename(Folder) + (IsFinishedReport(Folder) ? TEXT("") : TEXT(" (unfinished)"));
	}

	void RecheckReport()
	{
		const FString Params = FString::Printf(TEXT("-B -m tools.world_art.audit_dungeon_coverage --from \"%s\"%s"),
			*Report, bOpenOnly ? TEXT(" --open-only") : TEXT(""));
		Start(EAtlasJob::Audit, Params, TEXT("Re-checking the report's open contexts in the running game..."));
	}

	void ResumeReport()
	{
		const FString Params = FString::Printf(TEXT("-B -m tools.world_art.audit_dungeon_coverage --resume \"%s\""), *Report);
		Start(EAtlasJob::Audit, Params, TEXT("Resuming the run in the running game..."));
	}

	void CancelAudit()
	{
		// The tool sees its native job stop, cancels nothing further and exits.
		if (GEngine && GEditor && GEditor->PlayWorld)
		{
			GEngine->Exec(GEditor->PlayWorld, TEXT("ac.DungeonCoverage cancel"));
		}
		Status = TEXT("Cancelling the audit...");
	}

	void BuildStops()
	{
		const FString Params = FString::Printf(TEXT("-B -m tools.world_art.dungeon_atlas \"%s\" --show=\"%s\" --review=\"%s\"%s --no-load"),
			*Report, *Shows(), *Reviews(), bShared ? TEXT(" --shared") : TEXT(""));
		Start(EAtlasJob::Stops, Params, TEXT("Building the stops..."));
	}

	void Start(EAtlasJob Kind, const FString& Params, const FString& Message, const FString& SelectionFile = FString())
	{
		if (Running != EAtlasJob::None)
		{
			return;
		}
		Running = Kind;
		Status = Message;
		AuditProgress.Reset();
		Job = MakeShared<FAtlasJob, ESPMode::ThreadSafe>();
		const TSharedRef<FAtlasJob, ESPMode::ThreadSafe> Result = Job.ToSharedRef();
		const FString Root = AcBridgeEditorModulePrivate::RepoRoot();
		Task = Async(EAsyncExecution::ThreadPool, [Result, Params, Root, SelectionFile]()
		{
			int32 ReturnCode = -1;
			FString StdOut;
			FString StdErr;
			const bool bStarted = FPlatformProcess::ExecProcess(TEXT("python"), *Params, &ReturnCode, &StdOut, &StdErr, *Root);
			if (!SelectionFile.IsEmpty()) { IFileManager::Get().Delete(*SelectionFile); }
			FScopeLock Lock(&Result->Mutex);
			Result->bStarted = bStarted;
			Result->ReturnCode = ReturnCode;
			Result->StdOut = MoveTemp(StdOut);
			Result->StdErr = MoveTemp(StdErr);
			Result->bComplete = true;
		});
	}

	void PollJob()
	{
		if (Running == EAtlasJob::None || !Job.IsValid())
		{
			return;
		}
		FString StdOut;
		FString StdErr;
		bool bOk = false;
		{
			FScopeLock Lock(&Job->Mutex);
			if (!Job->bComplete)
			{
				if (Running == EAtlasJob::Audit && !AuditProgress.IsEmpty())
				{
					Status = TEXT("Auditing the set: ") + AuditProgress;
				}
				return;
			}
			bOk = Job->bStarted && Job->ReturnCode == 0;
			StdOut = Job->StdOut;
			StdErr = Job->StdErr;
		}
		const EAtlasJob Finished = Running;
		Running = EAtlasJob::None;
		Job.Reset();
		if (!bOk)
		{
			TArray<FString> Lines;
			(StdErr.IsEmpty() ? StdOut : StdErr).ParseIntoArrayLines(Lines);
			Status = FString::Printf(TEXT("%s failed: %s"), Finished == EAtlasJob::Audit ? TEXT("The audit")
				: Finished == EAtlasJob::Mark ? TEXT("Marking") : TEXT("Building the stops"),
				Lines.IsEmpty() ? TEXT("could not start python") : *Lines.Last());
			FString Stopped;
			if (Finished == EAtlasJob::Audit && !Lines.IsEmpty() && Lines.Last().Split(TEXT("--resume "), nullptr, &Stopped))
			{
				ListReports();
				Report = Stopped.TrimStartAndEnd();
				Status += TEXT(" Press Resume to finish it.");
			}
			return;
		}
		if (Finished == EAtlasJob::Audit)
		{
			// The tool's last line ends with the new report's summary.md: build its stops with the current filters.
			TArray<FString> Lines;
			StdOut.ParseIntoArrayLines(Lines);
			FString Summary = Lines.IsEmpty() ? FString() : Lines.Last();
			int32 Space = INDEX_NONE;
			if (Summary.FindLastChar(TEXT(' '), Space)) { Summary = Summary.Mid(Space + 1); }
			ListReports();
			if (Summary.EndsWith(TEXT("summary.md")))
			{
				Report = FPaths::GetPath(Summary);
			}
			Status = TEXT("Audit written: ") + Report;
			if (HasFilters()) { BuildStops(); }
			return;
		}
		if (Finished == EAtlasJob::Mark)
		{
			Reason.Reset();
			Status = StdOut.TrimStartAndEnd();
			if (AcDungeonAtlas::HasReviewSource())
			{
				FString Error;
				if (!AcDungeonAtlas::RefreshReviews(Error)) { Status += TEXT(" ") + Error; }
			}
			else
			{
				// One-time migration of a stop file written before stops carried their review keys.
				Report = AcDungeonAtlas::GetReport();
				BuildStops();
			}
			return;
		}
		FString Error;
		if (AcDungeonAtlas::Load(Error))
		{
			SyncStops();
			Status = StopItems.IsEmpty() ? FString(TEXT("No stops match the current filters."))
				: FString::Printf(TEXT("%d stops. Double-click a row, or Next, to go there."), StopItems.Num());
		}
		else
		{
			Status = Error;
		}
	}

	/** The running audit's own progress file: "<done> <total>" cells. */
	static FString ReadAuditProgress()
	{
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("DungeonCoverage");
		FString Text;
		// The run's own count first; a chunk's native count only when the run writes none.
		if (!FFileHelper::LoadFileToString(Text, *(Folder / TEXT("run.progress"))))
		{
			TArray<FString> Files;
			IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*.progress")), true, false);
			if (Files.IsEmpty() || !FFileHelper::LoadFileToString(Text, *(Folder / Files[0])))
			{
				return FString();
			}
		}
		FString Done;
		FString Total;
		return Text.TrimStartAndEnd().Split(TEXT(" "), &Done, &Total) ? FString::Printf(TEXT("%s of %s cells built"), *Done, *Total) : FString();
	}

	TArray<TSharedPtr<FString>> SetKinds;
	TSharedPtr<FString> SetKind;
	FString SetText;
	int32 Contexts = 2;
	int32 Limit = 400;
	TArray<TSharedPtr<FString>> Reports;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> ReportCombo;
	FString Report;
	bool bNative = true;
	bool bPartial = true;
	bool bDark = true;
	bool bMixed = true;
	bool bNeedsReview = true;
	bool bServer = true;
	bool bDressed = false;
	// The Review filter: every state but the closed ones (approved, intentional) by default.
	bool bReviewUnmarked = true;
	bool bReviewAgentFit = true;
	bool bReviewAgentLit = true;
	bool bReviewAgentFitLit = true;
	bool bReviewApproved = false;
	bool bReviewIntentional = false;
	bool bReviewChanged = true;
	bool bShared = false;
	bool bOpenOnly = false;
	bool bFollow = false;
	/** The reason an Intentional mark records. */
	FString Reason;
	/** What Follow last reported (it names the cell), so standing in one cell does not reselect it each second. */
	FString Followed;
	FString ShownArrivalNote;
	TArray<TSharedPtr<int32>> StopItems;
	TSharedPtr<SListView<TSharedPtr<int32>>> StopList;
	EAtlasJob Running = EAtlasJob::None;
	TSharedPtr<FAtlasJob, ESPMode::ThreadSafe> Job;
	TFuture<void> Task;
	FString AuditProgress;
	FString Status;
	double NextSync = 0.0;
	int32 SeenGeneration = INDEX_NONE;
};
}

static TSharedRef<SDockTab> AcSpawnDungeonAtlasTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SAcDungeonAtlasPanel)];
}

void AcDungeonAtlasPanel::Register()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(GAcDungeonAtlasTabName, FOnSpawnTab::CreateStatic(&AcSpawnDungeonAtlasTab))
		.SetDisplayName(LOCTEXT("TabName", "Dungeon Atlas"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Audit a dungeon finish set and walk its open families in Play in Editor."))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void AcDungeonAtlasPanel::Unregister()
{
	if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(GAcDungeonAtlasTabName)))
	{
		Tab->RequestCloseTab();
	}
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(GAcDungeonAtlasTabName);
}

void AcDungeonAtlasPanel::Open()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(GAcDungeonAtlasTabName));
}

static FAutoConsoleCommand GAcDungeonAtlasPanelCommand(
	TEXT("ac.DungeonAtlasPanel"),
	TEXT("Open the Dungeon Atlas tab (audit a finish set, walk its open families in Play in Editor)."),
	FConsoleCommandDelegate::CreateStatic(&AcDungeonAtlasPanel::Open));

#undef LOCTEXT_NAMESPACE
