#include "AcBugSnapshot.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcCameraOrbit.h"
#include "AcCinematicCameraDomain.h"
#include "AcInputActionCatalog.h"
#include "AcInventoryDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "AcRetailUiDomain.h"
#include "AcRetailUserPreferences.h"
#include "AcScreenshot.h"
#include "AcUiModel.h"
#include "MattekarPlayerSettings.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

extern "C" const char GAcCursorCertSourceCommit[];

static constexpr int32 LogTailLines = 50;
static constexpr int32 NearestObjects = 10;
static constexpr int64 LogTailBytes = 256 * 1024;
static constexpr float LandblockMeters = 192.0f;

FString AcBugSnapshot::FormatTeleloc(uint32 CellId, float X, float Y, float Z, float Qw, float Qx, float Qy, float Qz)
{
	return FString::Printf(TEXT("@teleloc 0x%08X [%.6f %.6f %.6f] %.6f %.6f %.6f %.6f"), CellId, X, Y, Z, Qw, Qx, Qy, Qz);
}

TArray<FString> AcBugSnapshot::TailLogLines(const FString& LogText, int32 Count, const FString& AccountName)
{
	TArray<FString> Lines;
	LogText.ParseIntoArrayLines(Lines, true);
	TArray<FString> Kept;
	for (int32 Index = Lines.Num() - 1; Index >= 0 && Kept.Num() < Count; --Index)
	{
		const FString& Line = Lines[Index];
		const bool bPrivate = Line.Contains(TEXT("Command Line"), ESearchCase::IgnoreCase) ||
			Line.Contains(TEXT("password"), ESearchCase::IgnoreCase) ||
			Line.Contains(TEXT("token"), ESearchCase::IgnoreCase) ||
			Line.Contains(TEXT(" -v "), ESearchCase::CaseSensitive) ||
			(!AccountName.IsEmpty() && Line.Contains(AccountName, ESearchCase::IgnoreCase));
		if (!bPrivate)
		{
			Kept.Insert(Line, 0);
		}
	}
	return Kept;
}

FString AcBugSnapshot::ReadLogTail()
{
	const FString Path = FGenericPlatformOutputDevices::GetAbsoluteLogFilename();
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_AllowWrite));
	if (!Reader)
	{
		return FString();
	}
	const int64 Size = Reader->TotalSize();
	const int64 Start = FMath::Max<int64>(0, Size - LogTailBytes);
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size - Start));
	Reader->Seek(Start);
	Reader->Serialize(Bytes.GetData(), Bytes.Num());
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	return FString(Text.Length(), Text.Get());
}

/** A landblock-local AC position in world meters (the landblock's corner plus the local origin). */
static FVector WorldMeters(const AcObject& Object)
{
	const float BlockX = static_cast<float>((Object.cell_id >> 24) & 0xFFu);
	const float BlockY = static_cast<float>((Object.cell_id >> 16) & 0xFFu);
	return FVector(BlockX * LandblockMeters + Object.origin.x, BlockY * LandblockMeters + Object.origin.y, Object.origin.z);
}

static const TCHAR* DescribeView(EAcCameraView View)
{
	switch (View)
	{
	case EAcCameraView::FirstPerson: return TEXT("first_person");
	case EAcCameraView::Map: return TEXT("map");
	case EAcCameraView::LookDown: return TEXT("look_down");
	default: return TEXT("follow");
	}
}

static EAcCameraView ParseView(const FString& Text)
{
	return Text == TEXT("first_person") ? EAcCameraView::FirstPerson
		: Text == TEXT("map") ? EAcCameraView::Map
		: Text == TEXT("look_down") ? EAcCameraView::LookDown : EAcCameraView::Follow;
}

void AcBugSnapshot::WriteOriginalViewBase(FJsonObject& Pose, const FAcOriginalViewCameraControls& Camera)
{
	if (Camera.HasTemporaryView())
	{
		const FAcOriginalViewViewpoint Viewpoint = Camera.GetRestorableViewpoint();
		const TSharedRef<FJsonObject> Base = MakeShared<FJsonObject>();
		Base->SetNumberField(TEXT("offset_x_m"), Viewpoint.OffsetMeters.X);
		Base->SetNumberField(TEXT("offset_y_m"), Viewpoint.OffsetMeters.Y);
		Base->SetNumberField(TEXT("offset_z_m"), Viewpoint.OffsetMeters.Z);
		Base->SetNumberField(TEXT("aim_pitch_deg"), Viewpoint.AimPitch);
		Pose.SetObjectField(TEXT("original_view_base"), Base);
	}
}

bool AcBugSnapshot::ReadOriginalViewBase(const FJsonObject& Pose, FAcOriginalViewViewpoint& OutViewpoint)
{
	const TSharedPtr<FJsonObject>* Base = nullptr;
	double X = 0.0;
	double Y = 0.0;
	double Z = 0.0;
	double AimPitch = 0.0;
	if (!Pose.TryGetObjectField(TEXT("original_view_base"), Base) || !Base || !*Base ||
		!(*Base)->TryGetNumberField(TEXT("offset_x_m"), X) ||
		!(*Base)->TryGetNumberField(TEXT("offset_y_m"), Y) ||
		!(*Base)->TryGetNumberField(TEXT("offset_z_m"), Z) ||
		!(*Base)->TryGetNumberField(TEXT("aim_pitch_deg"), AimPitch))
	{
		return false;
	}
	const auto FitsFloat = [](double Value) { return FMath::Abs(Value) <= TNumericLimits<float>::Max(); };
	if (!FitsFloat(X) || !FitsFloat(Y) || !FitsFloat(Z) || !FitsFloat(AimPitch))
	{
		return false;
	}
	OutViewpoint = {FVector3f(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z)),
		static_cast<float>(AimPitch)};
	return true;
}

static void AddOriginalViewRoomCells(FJsonObject& Visibility, TArray<FString>& Markdown, const TCHAR* Field,
	const TCHAR* Label, const TArray<uint32>& Cells)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	TArray<FString> Ids;
	for (const uint32 Cell : Cells)
	{
		const FString Id = FString::Printf(TEXT("0x%08X"), Cell);
		Values.Add(MakeShared<FJsonValueString>(Id));
		Ids.Add(Id);
	}
	Visibility.SetArrayField(Field, Values);
	Markdown.Add(FString::Printf(TEXT("  - %s (%d): %s"), Label, Ids.Num(), *FString::Join(Ids, TEXT(", "))));
}

static void AddPlayerCombatState(FJsonObject& Json, TArray<FString>& Markdown, const AcObject& Player,
	const UAcLobbyDomain* Lobby)
{
	const TSharedRef<FJsonObject> Motion = MakeShared<FJsonObject>();
	const FString Command = FString::Printf(TEXT("0x%08X"), Player.anim_state);
	const FString Clip = FString::Printf(TEXT("0x%08X"), Player.playback_anim_id);
	Motion->SetStringField(TEXT("command"), Command);
	Motion->SetStringField(TEXT("clip"), Clip);
	Motion->SetNumberField(TEXT("frame"), Player.playback_frame);
	Motion->SetNumberField(TEXT("rate"), Player.playback_framerate);
	Motion->SetNumberField(TEXT("generation"), Player.playback_seq);
	Motion->SetNumberField(TEXT("aux_commands"), Player.aux_cmds);
	Motion->SetArrayField(TEXT("velocity_m_s"), {
		MakeShared<FJsonValueNumber>(Player.velocity.x), MakeShared<FJsonValueNumber>(Player.velocity.y),
		MakeShared<FJsonValueNumber>(Player.velocity.z)});
	Json.SetObjectField(TEXT("player_motion"), Motion);
	Markdown.Add(FString::Printf(TEXT("- Player motion: %s, clip %s frame %.2f at %.2f fps (generation %u), ")
		TEXT("velocity [%.2f %.2f %.2f] m/s"), *Command, *Clip, Player.playback_frame, Player.playback_framerate,
		Player.playback_seq, Player.velocity.x, Player.velocity.y, Player.velocity.z));

	FAcNativeCombatSnapshot Snapshot;
	if (!Lobby || !Lobby->ReadNativeCombatSnapshot(Player.object_id, Snapshot))
	{
		return;
	}
	const TSharedRef<FJsonObject> Combat = MakeShared<FJsonObject>();
	const FString MoveToTarget = FString::Printf(TEXT("0x%08X"), Snapshot.MoveToTarget);
	Combat->SetBoolField(TEXT("move_to_active"), Snapshot.bMoveToActive);
	Combat->SetStringField(TEXT("move_to_target"), MoveToTarget);
	Combat->SetBoolField(TEXT("server_controlled"), Snapshot.bServerControlled);
	Combat->SetBoolField(TEXT("attack_in_progress"), Snapshot.bAttackInProgress);
	Combat->SetBoolField(TEXT("awaiting_attack_reply"), Snapshot.bAwaitingAttackReply);
	Markdown.Add(FString::Printf(TEXT("- Native combat: attack in progress %d, awaiting reply %d, ")
		TEXT("move-to active %d (target %s), server-controlled motion %d"), Snapshot.bAttackInProgress,
		Snapshot.bAwaitingAttackReply, Snapshot.bMoveToActive, *MoveToTarget, Snapshot.bServerControlled));
	const FAcNativeAttackRequestSnapshot& Attack = Snapshot.LastAttack;
	if (Attack.TargetId)
	{
		const TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
		const FString Target = FString::Printf(TEXT("0x%08X"), Attack.TargetId);
		const TCHAR* Kind = Attack.bMissile ? TEXT("missile") : TEXT("melee");
		const double Age = FMath::Max(0.0, FPlatformTime::Seconds() - Attack.SentAtSeconds);
		Request->SetStringField(TEXT("kind"), Kind);
		Request->SetStringField(TEXT("target"), Target);
		Request->SetNumberField(TEXT("sequence"), Attack.Sequence);
		Request->SetNumberField(TEXT("height"), Attack.Height);
		Request->SetNumberField(TEXT("power"), Attack.Power);
		Request->SetNumberField(TEXT("age_s"), Age);
		Combat->SetObjectField(TEXT("last_attack_request"), Request);
		Markdown.Add(FString::Printf(TEXT("  - Last %s request: target %s, sequence %u, height %u, power %.3f, %.3f s ago"),
			Kind, *Target, Attack.Sequence, Attack.Height, Attack.Power, Age));
	}
	Json.SetObjectField(TEXT("native_combat"), Combat);
}

static bool IsPreferenceOn(const TCHAR* Name)
{
	const FString Value = AcRetailUserPreferences::Read(Name).TrimStartAndEnd();
	return Value.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Value == TEXT("1");
}

// The saved settings that playtest reports have turned out to be (#7229): a saved Invert Vertical Look read as an
// inverted camera (#7159), and the Original View mouse-turning preset changes turning, mouse look and zoom keys.
static void AddKeySettings(FJsonObject& Json, TArray<FString>& Markdown, const UAcBridgeSubsystem& Subsystem)
{
	const TSharedRef<FJsonObject> Settings = MakeShared<FJsonObject>();
	const bool bInvertVertical = GetDefault<UMattekarPlayerSettings>()->GetInvertVerticalLook();
	const bool bMouseTurning = IsPreferenceOn(TEXT("Input.UseMouseTurning"));
	const bool bInvertMouseLook = IsPreferenceOn(TEXT("Input.InvertMouseLookYAxis"));
	Settings->SetBoolField(TEXT("invert_vertical_look"), bInvertVertical);
	Settings->SetBoolField(TEXT("original_view_mouse_turning"), bMouseTurning);
	Settings->SetBoolField(TEXT("original_view_invert_mouse_look"), bInvertMouseLook);
	Markdown.Add(FString::Printf(TEXT("- Settings: Invert Vertical Look %s; Original View mouse turning %s, invert mouse look %s"),
		bInvertVertical ? TEXT("on") : TEXT("off"), bMouseTurning ? TEXT("on") : TEXT("off"), bInvertMouseLook ? TEXT("on") : TEXT("off")));
	// The Original View 3D frame (the SmartBox) as its resize bars leave it on this viewport.
	FVector2D Viewport = FVector2D::ZeroVector;
	if (UGameViewportClient* Client = Subsystem.GetWorld() ? Subsystem.GetWorld()->GetGameViewport() : nullptr)
	{
		Client->GetViewportSize(Viewport);
	}
	FIntRect Frame{};
	const UAcRetailUiDomain* RetailUi = Subsystem.GetDomain<UAcRetailUiDomain>();
	if (RetailUi && RetailUi->FindSmartBoxViewBox(FIntPoint(FMath::RoundToInt(Viewport.X), FMath::RoundToInt(Viewport.Y)), Frame))
	{
		Settings->SetStringField(TEXT("original_view_frame"), FString::Printf(TEXT("%dx%d at %d,%d"),
			Frame.Width(), Frame.Height(), Frame.Min.X, Frame.Min.Y));
		Markdown.Add(FString::Printf(TEXT("- Original View frame: %dx%d at %d,%d"), Frame.Width(), Frame.Height(), Frame.Min.X, Frame.Min.Y));
	}
	else
	{
		Markdown.Add(TEXT("- Original View frame: not placed"));
	}
	Json.SetObjectField(TEXT("settings"), Settings);
}

FString AcBugSnapshot::Take(UAcBridgeSubsystem& Subsystem, FString& OutError)
{
	UWorld* World = Subsystem.GetWorld();
	// Milliseconds: two quick presses are two reports.
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S_%s"));
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("BugSnapshots"), Stamp));
	if (!IFileManager::Get().MakeDirectory(*Folder, true))
	{
		OutError = FString::Printf(TEXT("could not create %s"), *Folder);
		return FString();
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	TArray<FString> Md;
	Md.Add(FString::Printf(TEXT("## Bug snapshot %s"), *Stamp));
	Md.Add(FString());

	// Build and session.
	FString Release;
	FParse::Value(FCommandLine::Get(), TEXT("-MattekarRelease="), Release);
	const FString Commit = UTF8_TO_TCHAR(GAcCursorCertSourceCommit);
	const FString Build = FString::Printf(TEXT("%s %s commit %s"), Release.IsEmpty() ? TEXT("development") : *Release,
		LexToString(FApp::GetBuildConfiguration()), *Commit);
	const UAcLobbyDomain* Lobby = Subsystem.GetDomain<UAcLobbyDomain>();
	const bool bNative = Lobby && Lobby->IsNativeBackend();
	const UAcLegacyViewDomain* LegacyView = Subsystem.GetDomain<UAcLegacyViewDomain>();
	const bool bOriginalView = LegacyView && LegacyView->GetMode() != EAcLegacyViewMode::Remastered;
	const bool bClassic = GetDefault<UMattekarPlayerSettings>()->GetDefaultKeybindPreset() == EAcInputPreset::Classic;
	Json->SetStringField(TEXT("build"), Build);
	Json->SetStringField(TEXT("backend"), bNative ? TEXT("native") : TEXT("retail"));
	Json->SetStringField(TEXT("view"), bOriginalView ? TEXT("original") : TEXT("remastered"));
	Json->SetStringField(TEXT("key_preset"), bClassic ? TEXT("classic") : TEXT("modern"));
	Md.Add(FString::Printf(TEXT("- Build: %s"), *Build));
	Md.Add(FString::Printf(TEXT("- Backend: %s; view: %s; keys: %s"), bNative ? TEXT("native") : TEXT("retail"),
		bOriginalView ? TEXT("Original View") : TEXT("Remastered"), bClassic ? TEXT("Classic") : TEXT("Modern")));
	AddKeySettings(*Json, Md, Subsystem);
	// An Original View entry that has not shown yet says what it waits for (#7157, #7229).
	FString EntryWait;
	double EntryWaitSeconds = 0.0;
	if (LegacyView && LegacyView->DescribeEntryWait(EntryWait, EntryWaitSeconds))
	{
		const TSharedRef<FJsonObject> Wait = MakeShared<FJsonObject>();
		Wait->SetStringField(TEXT("reason"), EntryWait);
		Wait->SetNumberField(TEXT("waited_s"), EntryWaitSeconds);
		Json->SetObjectField(TEXT("original_view_entry_wait"), Wait);
		Md.Add(FString::Printf(TEXT("- Original View entry waiting %.2f s: %s"), EntryWaitSeconds, *EntryWait));
	}

	uint32 ViewerCell = 0;
	TArray<uint32> VisibleCells;
	TArray<uint32> DrawnCells;
	if (LegacyView && LegacyView->CopyOriginalViewRoomVisibility(ViewerCell, VisibleCells, DrawnCells))
	{
		const TSharedRef<FJsonObject> Visibility = MakeShared<FJsonObject>();
		const FString Viewer = FString::Printf(TEXT("0x%08X"), ViewerCell);
		Visibility->SetStringField(TEXT("viewer_cell"), Viewer);
		Md.Add(FString::Printf(TEXT("- Original View viewer cell: %s"), *Viewer));
		AddOriginalViewRoomCells(*Visibility, Md, TEXT("visible_cells"), TEXT("Visible cells"), VisibleCells);
		AddOriginalViewRoomCells(*Visibility, Md, TEXT("drawn_cells"), TEXT("Room shells submitted"), DrawnCells);
		Json->SetObjectField(TEXT("original_view_visibility"), Visibility);
	}

	// The player's place, and everything near it.
	const UAcPresentationFrameDomain* Frames = Subsystem.GetDomain<UAcPresentationFrameDomain>();
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Frames ? Frames->GetPresentationFrame() : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* PlayerRow = Frame ? Frame->FindObject(Frame->PlayerGuid) : nullptr;
	const UAcInventoryDomain* Inventory = Subsystem.GetDomain<UAcInventoryDomain>();
	const auto NameOf = [Inventory](uint32 Id) { return Inventory ? Inventory->FindObjectName(Id) : FString(); };
	if (PlayerRow)
	{
		const AcObject& Player = PlayerRow->Object;
		const FString Teleloc = FormatTeleloc(Player.cell_id, Player.origin.x, Player.origin.y, Player.origin.z,
			Player.rotation.w, Player.rotation.x, Player.rotation.y, Player.rotation.z);
		Json->SetStringField(TEXT("teleloc"), Teleloc);
		Json->SetStringField(TEXT("cell"), FString::Printf(TEXT("0x%08X"), Player.cell_id));
		Json->SetNumberField(TEXT("heading_deg"), Frame->PlayerCharacterHeadingDeg);
		Md.Add(FString::Printf(TEXT("- Player: cell 0x%08X, heading %.1f deg"), Player.cell_id, Frame->PlayerCharacterHeadingDeg));
		Md.Add(FString::Printf(TEXT("- Teleport (admin): `%s`"), *Teleloc));
		AddPlayerCombatState(*Json, Md, Player, bNative && Frame->bNativeSource ? Lobby : nullptr);
		const FVector PlayerPosition = WorldMeters(Player);
		TArray<TPair<double, const AcObject*>> Near;
		for (const FAcAnimatedObjectPresentationFrameV1& Row : Frame->Objects)
		{
			if (Row.Object.object_id != Player.object_id)
			{
				Near.Emplace(FVector::Dist(WorldMeters(Row.Object), PlayerPosition), &Row.Object);
			}
		}
		Near.Sort([](const TPair<double, const AcObject*>& A, const TPair<double, const AcObject*>& B) { return A.Key < B.Key; });
		TArray<TSharedPtr<FJsonValue>> NearJson;
		Md.Add(TEXT("- Nearest objects:"));
		for (int32 Index = 0; Index < FMath::Min(NearestObjects, Near.Num()); ++Index)
		{
			const AcObject& Object = *Near[Index].Value;
			const FString Name = NameOf(Object.object_id);
			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("id"), FString::Printf(TEXT("0x%08X"), Object.object_id));
			Entry->SetStringField(TEXT("name"), Name);
			Entry->SetStringField(TEXT("setup"), FString::Printf(TEXT("0x%08X"), Object.setup_id));
			Entry->SetNumberField(TEXT("wcid"), Object.weenie_class_id);
			Entry->SetNumberField(TEXT("distance_m"), Near[Index].Key);
			NearJson.Add(MakeShared<FJsonValueObject>(Entry));
			Md.Add(FString::Printf(TEXT("  - 0x%08X %s, setup 0x%08X, wcid %u, %.1f m"), Object.object_id,
				Name.IsEmpty() ? TEXT("(unnamed)") : *Name, Object.setup_id, Object.weenie_class_id, Near[Index].Key));
		}
		Json->SetArrayField(TEXT("nearest"), NearJson);
	}
	else
	{
		Md.Add(TEXT("- Player: not in the world"));
	}

	// The selection.
	const UAcUiModel* UiModel = Subsystem.GetUiModel();
	if (UiModel && UiModel->GetSelection().bValid && UiModel->GetSelection().SelectedIid > 0)
	{
		const FAcUiSelection& Selection = UiModel->GetSelection();
		const uint32 Id = static_cast<uint32>(Selection.SelectedIid);
		const FAcAnimatedObjectPresentationFrameV1* Row = Frame ? Frame->FindObject(Id) : nullptr;
		const TSharedRef<FJsonObject> Selected = MakeShared<FJsonObject>();
		Selected->SetStringField(TEXT("id"), FString::Printf(TEXT("0x%08X"), Id));
		Selected->SetStringField(TEXT("name"), Selection.Name);
		Selected->SetNumberField(TEXT("wcid"), Row ? Row->Object.weenie_class_id : 0u);
		Selected->SetStringField(TEXT("setup"), FString::Printf(TEXT("0x%08X"), Row ? Row->Object.setup_id : 0u));
		Json->SetObjectField(TEXT("selected"), Selected);
		Md.Add(FString::Printf(TEXT("- Selected: 0x%08X %s, wcid %u, setup 0x%08X"), Id, *Selection.Name,
			Row ? Row->Object.weenie_class_id : 0u, Row ? Row->Object.setup_id : 0u));
	}

	// The camera.
	const UAcBridgeInput* Input = Subsystem.GetInputSource();
	const UAcCameraDomain* Camera = Subsystem.GetDomain<UAcCameraDomain>();
	const AActor* CameraActor = Camera ? Camera->GetCameraActor() : nullptr;
	if (Input)
	{
		const TSharedRef<FJsonObject> Pose = MakeShared<FJsonObject>();
		Pose->SetStringField(TEXT("view"), DescribeView(Input->GetCameraView()));
		Pose->SetNumberField(TEXT("pitch_deg"), Input->GetCameraPitchDeg());
		Pose->SetNumberField(TEXT("arm_length_cm"), Input->GetCameraArmLengthCm());
		Pose->SetNumberField(TEXT("shoulder_side"), Input->GetCameraShoulderSide());
		WriteOriginalViewBase(*Pose, Input->GetOriginalViewCamera());
		if (CameraActor)
		{
			const FVector Location = CameraActor->GetActorLocation();
			const FRotator Rotation = CameraActor->GetActorRotation();
			Pose->SetNumberField(TEXT("world_yaw_deg"), Rotation.Yaw);
			Pose->SetStringField(TEXT("world_location_cm"), Location.ToString());
			Pose->SetStringField(TEXT("world_rotation"), Rotation.ToString());
		}
		Json->SetObjectField(TEXT("camera"), Pose);
		Md.Add(FString::Printf(TEXT("- Camera: %s, pitch %.1f deg, distance %.0f cm, shoulder %d%s"),
			DescribeView(Input->GetCameraView()), Input->GetCameraPitchDeg(), Input->GetCameraArmLengthCm(),
			Input->GetCameraShoulderSide(),
			CameraActor ? *FString::Printf(TEXT(", yaw %.1f deg"), CameraActor->GetActorRotation().Yaw) : TEXT("")));
	}
	if (const UAcCinematicCameraDomain* Cinematic = Subsystem.GetDomain<UAcCinematicCameraDomain>())
	{
		FString BookmarkText;
		FString BookmarkError;
		TSharedPtr<FJsonObject> Bookmark;
		if (Cinematic->MakeBookmark(TEXT("bug_snapshot"), BookmarkText, BookmarkError) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(BookmarkText), Bookmark) && Bookmark)
		{
			Json->SetObjectField(TEXT("bookmark"), Bookmark);
		}
	}

	// Quality, resolution and Decal.
	const UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings();
	const int32 Quality = Settings ? Settings->GetOverallScalabilityLevel() : -1;
	FVector2D Viewport = FVector2D::ZeroVector;
	if (UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr)
	{
		Client->GetViewportSize(Viewport);
	}
	const bool bDecalChosen = Lobby && Lobby->IsLoadDecalChosen();
	const bool bDecalOpen = Lobby && !Lobby->GetNativeDecalEndpoint().IsEmpty();
	Json->SetNumberField(TEXT("overall_quality"), Quality);
	Json->SetStringField(TEXT("resolution"), FString::Printf(TEXT("%dx%d"), FMath::RoundToInt(Viewport.X), FMath::RoundToInt(Viewport.Y)));
	Json->SetBoolField(TEXT("decal_chosen"), bDecalChosen);
	Json->SetBoolField(TEXT("decal_endpoint_open"), bDecalOpen);
	Md.Add(FString::Printf(TEXT("- Quality %d (-1 custom), viewport %dx%d, Decal %s"), Quality, FMath::RoundToInt(Viewport.X),
		FMath::RoundToInt(Viewport.Y), bDecalChosen ? (bDecalOpen ? TEXT("loaded") : TEXT("chosen, not open")) : TEXT("off")));

	// The screenshot: the game viewport, never the editor around it. In the world it keeps the HUD, which shows no
	// account name, password or token (a HUD bug needs it, and the screenshot stays local). Outside it, the login and
	// character screens name the account, so only the scene is kept.
	FString ShotPath;
	FString ShotError;
	const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(PlayerRow ? TEXT("ui") : TEXT("viewport"));
	const bool bShot = Mode && World &&
		AcScreenshot::CaptureGameViewport(World->GetGameViewport(), *Mode, FPaths::Combine(Folder, TEXT("screenshot")), ShotPath, ShotError);
	Json->SetStringField(TEXT("screenshot"), bShot ? FPaths::GetCleanFilename(ShotPath) : FString());
	Md.Add(bShot ? TEXT("- Screenshot: screenshot.png, kept locally. An Original View screenshot shows retail art: share it with the team, never in a public issue.")
		: *FString::Printf(TEXT("- Screenshot: none (%s)"), *ShotError));

	// The log's last lines, without anything that could carry a credential.
	const TArray<FString> Log = TailLogLines(ReadLogTail(), LogTailLines, Lobby ? Lobby->GetLoginAccountName() : FString());
	TArray<TSharedPtr<FJsonValue>> LogLinesJson;
	for (const FString& Line : Log)
	{
		LogLinesJson.Add(MakeShared<FJsonValueString>(Line));
	}
	Json->SetArrayField(TEXT("log_tail"), LogLinesJson);
	Md.Add(FString());
	Md.Add(TEXT("<details><summary>Last log lines</summary>"));
	Md.Add(FString());
	Md.Add(TEXT("```"));
	Md.Append(Log);
	Md.Add(TEXT("```"));
	Md.Add(TEXT("</details>"));

	FString JsonText;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonText);
	FJsonSerializer::Serialize(Json, Writer);
	if (!FFileHelper::SaveStringToFile(JsonText, *FPaths::Combine(Folder, TEXT("snapshot.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
		!FFileHelper::SaveStringToFile(FString::Join(Md, TEXT("\n")) + TEXT("\n"), *FPaths::Combine(Folder, TEXT("snapshot.md")),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("could not write the snapshot files in %s"), *Folder);
		return FString();
	}
	FPlatformApplicationMisc::ClipboardCopy(*Folder);
	if (UAcUiModel* Model = Subsystem.GetUiModel())
	{
		Model->ShowLocalNotice(FString::Printf(TEXT("Bug snapshot saved to %s (path copied)."), *Folder));
	}
	UE_LOG(LogAcBridge, Log, TEXT("Bug snapshot written to %s"), *Folder);
	return Folder;
}

bool AcBugSnapshot::Restore(UAcBridgeSubsystem& Subsystem, const FString& Path, FString& OutError)
{
	const FString File = Path.EndsWith(TEXT(".json")) ? Path : FPaths::Combine(Path, TEXT("snapshot.json"));
	FString Text;
	TSharedPtr<FJsonObject> Json;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json)
	{
		OutError = FString::Printf(TEXT("could not read %s"), *File);
		return false;
	}
	UAcUiModel* UiModel = Subsystem.GetUiModel();
	FString Teleloc;
	if (!UiModel || !Json->TryGetStringField(TEXT("teleloc"), Teleloc) || !UiModel->SendChat(Teleloc))
	{
		OutError = TEXT("the snapshot has no place to teleport to, or the command could not be sent");
		return false;
	}
	const TSharedPtr<FJsonObject>* Pose = nullptr;
	UAcBridgeInput* Input = Subsystem.GetInputSource();
	if (Input && Json->TryGetObjectField(TEXT("camera"), Pose) && Pose)
	{
		const EAcCameraView View = ParseView((*Pose)->GetStringField(TEXT("view")));
		FAcOriginalViewViewpoint OriginalViewBase;
		const bool bHasOriginalViewBase = (View == EAcCameraView::Map || View == EAcCameraView::LookDown) &&
			ReadOriginalViewBase(**Pose, OriginalViewBase);
		Input->RestoreCameraPose(View, static_cast<float>((*Pose)->GetNumberField(TEXT("pitch_deg"))),
			static_cast<float>((*Pose)->GetNumberField(TEXT("arm_length_cm"))),
			static_cast<int32>((*Pose)->GetNumberField(TEXT("shoulder_side"))),
			bHasOriginalViewBase ? &OriginalViewBase : nullptr);
		double SavedYaw = 0.0;
		if (View == EAcCameraView::Follow && (*Pose)->TryGetNumberField(TEXT("world_yaw_deg"), SavedYaw))
		{
			// The free orbit's yaw is absolute: turn it once the teleport has landed.
			const TWeakObjectPtr<UAcBridgeSubsystem> Weak(&Subsystem);
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, SavedYaw](float)
			{
				UAcBridgeSubsystem* Owner = Weak.Get();
				const UAcCameraDomain* Camera = Owner ? Owner->GetDomain<UAcCameraDomain>() : nullptr;
				const AActor* Actor = Camera ? Camera->GetCameraActor() : nullptr;
				if (UAcBridgeInput* Later = Owner ? Owner->GetInputSource() : nullptr; Later && Actor)
				{
					Later->AddCameraOrbitYaw(FMath::FindDeltaAngleDegrees(Actor->GetActorRotation().Yaw, static_cast<float>(SavedYaw)));
				}
				return false;
			}), 3.0f);
		}
	}
	UE_LOG(LogAcBridge, Log, TEXT("Bug snapshot restored from %s"), *File);
	return true;
}

static UAcBridgeSubsystem* FindSnapshotSubsystem(UWorld* World)
{
	return World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
}

static FAutoConsoleCommandWithWorldAndArgs GAcBugSnapshotCommand(
	TEXT("ac.BugSnapshot"),
	TEXT("#6065: write a bug snapshot (screenshot, snapshot.json, snapshot.md) under Saved/BugSnapshots, as Ctrl+Shift+F12 does."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		(void)Args;
		FString Error;
		if (UAcBridgeSubsystem* Subsystem = FindSnapshotSubsystem(World); !Subsystem || AcBugSnapshot::Take(*Subsystem, Error).IsEmpty())
		{
			UE_LOG(LogAcBridge, Warning, TEXT("ac.BugSnapshot failed: %s"), Subsystem ? *Error : TEXT("no game world"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcBugSnapshotRestoreCommand(
	TEXT("ac.BugSnapshot.Restore"),
	TEXT("#6065: ac.BugSnapshot.Restore <folder or snapshot.json>: teleport there (admin @teleloc) and restore the camera pose."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		FString Error;
		UAcBridgeSubsystem* Subsystem = FindSnapshotSubsystem(World);
		if (Args.Num() < 1 || !Subsystem || !AcBugSnapshot::Restore(*Subsystem, FString::Join(Args, TEXT(" ")), Error))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("ac.BugSnapshot.Restore failed: %s"),
				Args.Num() < 1 ? TEXT("name a snapshot folder or its snapshot.json") : Subsystem ? *Error : TEXT("no game world"));
		}
	}));
