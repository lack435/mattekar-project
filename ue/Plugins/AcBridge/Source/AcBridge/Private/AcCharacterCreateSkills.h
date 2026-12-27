#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterCreateSkills.generated.h"

class UAcCharacterCreateSkillMarks;
class UAcUiButton;
class UAcUiListRow;
class UOverlay;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;

/** One skill as the page shows it. */
struct FAcCharacterCreateSkill
{
	int32 SkillId = INDEX_NONE;
	/** AcPreWorldCreationSkills::EGroup. */
	int32 Group = 0;
	FText Name;
	/** 1 untrained, 2 trained, 3 specialized. */
	uint32 Level = 1u;
	/** Credits went into it: what everybody has for nothing is not chosen. */
	bool bChosen = false;
	int32 RaiseCost = 0;
	/** The step exists, and can be taken now. */
	bool bHasLower = false;
	bool bHasRaise = false;
	bool bCanLower = false;
	bool bCanRaise = false;
};

/** What the page says of the skill it is on; empty parts are left out. */
struct FAcCharacterCreateSkillWords
{
	/** "Specialized, 60". */
	FText State;
	FText Description;
	FText Formula;
	/** Why a step cannot be taken, or what training would allow. */
	FText Reason;
	FText Gear;
	FText GearNote;
};

/** A skill's row, by its parts. */
USTRUCT()
struct FAcCharacterCreateSkillRow
{
	GENERATED_BODY()

	UPROPERTY(Transient) TObjectPtr<UOverlay> Box = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> Row = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Name = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateSkillMarks> Marks = nullptr;
	/** The level in words: beside the marks, or under the name where there is no room for that. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StateUnder = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StateBeside = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> StateBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> LowerBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> RaiseBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Lower = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Raise = nullptr;
};

/** Direction: -1 lower, 1 raise, 0 the row itself. */
DECLARE_DELEGATE_TwoParams(FAcCharacterCreateSkillPressed, int32 /*SkillId*/, int32 /*Direction*/);

/**
 * The creator's skills over its scene (#9476): every skill in its place under a heading for what it is for, with its level
 * in two marks and a word, a button down and one up with what that costs; and the words about the one looked at. A skill
 * never moves when it is raised or lowered. It decides nothing: the screen works out each line and takes each press.
 */
UCLASS()
class UAcCharacterCreateSkills final : public UObject
{
	GENERATED_BODY()

public:
	void Build(UWidgetTree& InTree);
	UWidget& GetList() const;
	/** The words about one skill, into Column. */
	void BuildWords(UVerticalBox& Column);
	/** Puts the rows under their groups in this order. Never while a press on one of them is on its way. */
	void Layout(TConstArrayView<FAcCharacterCreateSkill> Skills);
	/** The laid out rows' levels, buttons and choice. */
	void Show(TConstArrayView<FAcCharacterCreateSkill> Skills, int32 Selected);
	void Select(int32 SkillId);
	void ShowWords(const FAcCharacterCreateSkillWords& Words);
	/** Width: the room a row has. */
	void Fit(float Width);
	const FAcCharacterCreateSkillRow* FindRow(int32 SkillId) const { return Rows.Find(SkillId); }
	FAcCharacterCreateSkillPressed& OnPressed() { return Pressed; }

private:
	void AddGroups();
	FAcCharacterCreateSkillRow& FindOrAddRow(int32 SkillId);
	UAcUiButton* AddButton(const FString& Name, int32 SkillId, int32 Direction, USizeBox*& OutBox);
	void FitRow(FAcCharacterCreateSkillRow& Row) const;
	void HandleRow(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> List = nullptr;
	/** By group: all of it, its rows, and how many are chosen. */
	UPROPERTY(Transient) TArray<TObjectPtr<UVerticalBox>> Groups;
	UPROPERTY(Transient) TArray<TObjectPtr<UVerticalBox>> GroupRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> GroupNotes;
	/** Kept by skill id. */
	UPROPERTY(Transient) TMap<int32, FAcCharacterCreateSkillRow> Rows;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> WordLines;
	FAcCharacterCreateSkillPressed Pressed;
	float FittedWidth = 0.0f;
	float FittedTextScale = 0.0f;
	bool bStateUnder = false;
};
