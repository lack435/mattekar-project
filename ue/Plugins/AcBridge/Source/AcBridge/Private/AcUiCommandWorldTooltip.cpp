#include "AcUiCommand.h"

#if !UE_BUILD_SHIPPING

#include "AcBridgeSubsystem.h"
#include "AcWorldTooltipDomain.h"
#include "AcWorldTooltipWidget.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Misc/CString.h"

// #2209: `ac_ui world_tooltip op=pose|end`. The world tooltip follows the free pointer's hover pick, which a
// capture cannot hold still; a pose names one object as if the pointer rested on it, at its anchor, until
// op=end. It sends no pointer event (the OS cursor, focus and capture are never touched) and saves nothing.

/** iid: hex (0x-prefixed or not, as profile gids are), a number, or "player". 0 when it is not one. */
static uint32 ReadUiWorldTooltipIid(const FJsonObject& Params, uint32 PlayerIid, FString& OutError)
{
	double Number = 0.0;
	if (Params.TryGetNumberField(TEXT("iid"), Number))
	{
		if (Number >= 1.0 && Number <= 4294967295.0 && Number == FMath::FloorToDouble(Number))
		{
			return static_cast<uint32>(Number);
		}
		OutError = TEXT("world_tooltip iid must be a whole number from 1 to 0xFFFFFFFF");
		return 0u;
	}
	FString Text;
	if (!Params.TryGetStringField(TEXT("iid"), Text) || Text.Equals(TEXT("player"), ESearchCase::IgnoreCase))
	{
		if (PlayerIid == 0u)
		{
			OutError = TEXT("world_tooltip: no player in world to pose on (give iid)");
		}
		return PlayerIid;
	}
	Text.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	const uint64 Value = Text.Len() >= 1 && Text.Len() <= 8 ? FCString::Strtoui64(*Text, nullptr, 16) : 0ull;
	if (Value == 0ull)
	{
		OutError = TEXT("world_tooltip iid must be hex (0x50000001), a number, or player");
	}
	return static_cast<uint32>(Value);
}

static bool ReadUiWorldTooltipPose(const FJsonObject& Params, uint32 PlayerIid, FAcWorldTooltipPose& OutPose, FString& OutError)
{
	OutPose.Iid = ReadUiWorldTooltipIid(Params, PlayerIid, OutError);
	if (OutPose.Iid == 0u)
	{
		return false;
	}
	FString Anchor;
	// Omitted, the anchor is the player's setting (World Tooltip Off shows nothing).
	if (Params.TryGetStringField(TEXT("anchor"), Anchor))
	{
		if (Anchor != TEXT("at_cursor") && Anchor != TEXT("bottom_right"))
		{
			OutError = TEXT("world_tooltip anchor must be bottom_right or at_cursor");
			return false;
		}
		OutPose.Anchor = Anchor == TEXT("at_cursor") ? EAcWorldTooltipAnchor::AtCursor : EAcWorldTooltipAnchor::BottomRight;
	}
	double X = 0.0;
	double Y = 0.0;
	const bool bX = Params.TryGetNumberField(TEXT("x"), X);
	const bool bY = Params.TryGetNumberField(TEXT("y"), Y);
	if (bX != bY || (bX && (X < 0.0 || Y < 0.0)))
	{
		OutError = TEXT("world_tooltip x and y go together: the pointer in layout units, from the viewport's top-left");
		return false;
	}
	if (bX)
	{
		OutPose.CursorUnits = FVector2D(X, Y);
	}
	Params.TryGetStringField(TEXT("label"), OutPose.Name);
	FString Kind;
	if (Params.TryGetStringField(TEXT("kind"), Kind))
	{
		const TPair<const TCHAR*, EAcWorldTooltipKind> Kinds[] = {{TEXT("creature"), EAcWorldTooltipKind::Creature},
			{TEXT("door"), EAcWorldTooltipKind::Door}, {TEXT("item"), EAcWorldTooltipKind::Item},
			{TEXT("self"), EAcWorldTooltipKind::Self}};
		for (const TPair<const TCHAR*, EAcWorldTooltipKind>& Candidate : Kinds)
		{
			if (Kind == Candidate.Key)
			{
				OutPose.Kind = Candidate.Value;
			}
		}
		if (!OutPose.Kind.IsSet())
		{
			OutError = TEXT("world_tooltip kind must be creature, door, item or self");
			return false;
		}
	}
	double Health = 0.0;
	if (Params.TryGetNumberField(TEXT("health"), Health))
	{
		if (Health < 0.0 || Health > 100.0 || Health != FMath::FloorToDouble(Health))
		{
			OutError = TEXT("world_tooltip health must be a whole percent from 0 to 100");
			return false;
		}
		OutPose.HealthPercent = static_cast<int32>(Health);
	}
	double Level = 0.0;
	if (Params.TryGetNumberField(TEXT("level"), Level))
	{
		if (Level < 1.0 || Level > 100000.0 || Level != FMath::FloorToDouble(Level))
		{
			OutError = TEXT("world_tooltip level must be a whole number from 1");
			return false;
		}
		OutPose.Level = static_cast<int32>(Level);
	}
	return true;
}

bool AcUiCommand::ExecuteWorldTooltip(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	FString Op;
	if (!Params.TryGetStringField(TEXT("op"), Op) || (Op != TEXT("pose") && Op != TEXT("end")))
	{
		OutError = TEXT("world_tooltip needs op: pose (with iid, anchor, x, y, label, kind, health, level) or end");
		return false;
	}
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	UAcWorldTooltipDomain* Domain = Bridge != nullptr ? Bridge->GetDomain<UAcWorldTooltipDomain>() : nullptr;
	if (Domain == nullptr)
	{
		OutError = TEXT("world_tooltip: no world tooltip domain (get in world first)");
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("world_tooltip"));
	Json->SetStringField(TEXT("tooltip_op"), Op);
	if (Op == TEXT("end"))
	{
		Json->SetBoolField(TEXT("ended"), Domain->IsPosed());
		Domain->ClearPose();
	}
	else
	{
		FAcWorldTooltipPose Pose;
		if (!ReadUiWorldTooltipPose(Params, Bridge->GetLastPublishedPlayerId(), Pose, OutError))
		{
			return false;
		}
		Domain->SetPose(Pose);
		Json->SetStringField(TEXT("iid"), FString::Printf(TEXT("0x%08X"), Pose.Iid));
		Json->SetStringField(TEXT("anchor"), !Pose.Anchor.IsSet() ? TEXT("player")
			: Pose.Anchor.GetValue() == EAcWorldTooltipAnchor::AtCursor ? TEXT("at_cursor") : TEXT("bottom_right"));
	}
	OutResult.Json = Json;
	OutResult.StatePanelId = TEXT("WorldTooltip");
	// What it shows is read once the frames have settled (the lines are built on the domain's next tick).
	OutResult.OnSettled = [WeakDomain = TWeakObjectPtr<UAcWorldTooltipDomain>(Domain)](FJsonObject& Settled)
	{
		const UAcWorldTooltipWidget* Widget = WeakDomain.IsValid() ? WeakDomain->GetWidget() : nullptr;
		const bool bShown = Widget != nullptr && Widget->IsShowing();
		Settled.SetBoolField(TEXT("shown"), bShown);
		Settled.SetStringField(TEXT("text"), bShown ? Widget->GetContent().ToText().ToString() : FString());
		Settled.SetNumberField(TEXT("level"), Widget != nullptr ? Widget->GetShownLevel() : 0);
		Settled.SetBoolField(TEXT("level_unknown"), Widget != nullptr && Widget->IsShowingUnknownLevel());
		FBox2D Rect(ForceInit);
		if (Widget != nullptr && Widget->GetPlacedRect(Rect))
		{
			TArray<TSharedPtr<FJsonValue>> Units;
			for (const double Value : {Rect.Min.X, Rect.Min.Y, Rect.GetSize().X, Rect.GetSize().Y})
			{
				Units.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value * 10.0) / 10.0));
			}
			Settled.SetArrayField(TEXT("placed_units"), Units);
		}
	};
	return true;
}

#endif // !UE_BUILD_SHIPPING
