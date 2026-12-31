#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)
THIRD_PARTY_INCLUDES_END

#include "AcBridgeReaderTypes.h"
#include "Containers/ArrayView.h"
#include "Tasks/Task.h"

class FAcMessageShadowComparison;
class UAcMessageShadowDomain;
namespace AcCore { class FShadowState; class FPlayerStateActions; struct FPlayerDescriptionQualities; struct FTextureMapChange; }

struct FAcBookSessionState;
struct FAcInventoryOrderChange;
struct FAcMiniGameSessionState;
struct FAcNativeCharacterData;
struct FAcNativeOriginalViewFrame;
struct FAcNativePaletteStamps;
struct FAcNativeParticleEvent;
struct FAcNativeUiEvent;
class FAcNativePresentationAudit;
class UAcLobbyDomain;

/**
 * Reads one backend for its lifetime. Retail opens the injected client's existing named
 * section read-only on Windows. Native reads the session's world, selection and inventory
 * snapshots on the game thread.
 */
class FAcBridgeReader
{
public:
	// Out-of-line because Scratch's pointee is only forward-declared here.
	explicit FAcBridgeReader(const UAcLobbyDomain* InNativeLobby = nullptr);
	~FAcBridgeReader();

	/** Try to open the existing shared section read-only. Cheap no-op if already open. */
	bool EnsureOpen();
	void Close();
	bool IsConnected() const { return IsNative() ? NativeEpoch != 0 : Shared != nullptr; }
	bool IsNative() const { return NativeLobby != nullptr; }
	const FString* FindNativeDatDirectory() const;
	/** Capture the in-process session once before dispatching domains on the game thread. */
	void RefreshNativeFrame(bool bIncludeOriginalViewForEntry);
	/** The current frame's native player qualities, borrowed on the game thread. */
	const AcCore::FPlayerDescriptionQualities* FindNativePlayerQualities(uint32 PlayerId) const;
	uint32 GetNativeTeleportSequence() const { return NativeEpoch ? uint32{NativeTeleportStamp} + 1 : 0; }

	/**
	 * Copy a consistent active frame into Out (seqlock-validated). Returns false if
	 * not open, the contract magic/version mismatches, or the read couldn't settle.
	 * A true return does NOT imply in-world -- inspect Out.header.flags for
	 * AC_FRAME_IN_WORLD to tell a live frame from a pre-login one.
	 * Bounded by the published counts (issue #1268): every variable-length array is copied only
	 * up to the count its header declares, so a 6.5 MB frame with ~160 objects costs a few
	 * hundred KB. Entries BEYOND a count are unspecified in Out (an earlier read's bytes);
	 * every consumer bounds its reads by the same counts, and the writer never zeroed that
	 * tail either. A frame already delivered (same buffer, seq and Out) is not copied again.
	 * Native callers may ask for translucency (#5673) and part poses (#5715), not attachments.
	 * OutPalettes describes Out's palette slots: a native palette they already hold is not copied again.
	 */
	bool ReadFrame(AcBridgeFrame& Out, AcAnimationPartFrame* OutParts = nullptr,
		AcTranslucencyFrame* OutTranslucency = nullptr, AcAttachmentFrame* OutAttachments = nullptr,
		FAcNativePaletteStamps* OutPalettes = nullptr) const;
	/** One seqlock-protected bounded copy of a single published buffer (see ReadFrame); static
	 *  so the copy contract is unit-testable without a section. False (Out possibly partially
	 *  written) when the writer was mid-update or lapped the copy; the caller retries. The
	 *  optional v91 part-pose, v92 translucency and v95 attachment frames are copied inside
	 *  the same window and must carry the frame's frame_index; each is all-or-nothing (source
	 *  and out both set, or both null). With both palette stamps, a slot both number alike is not copied. */
	static ACBRIDGE_API bool CopyPublishedFrame(const AcBridgeFrame& Source, AcBridgeFrame& Out,
		const AcAnimationPartFrame* SourceParts = nullptr, AcAnimationPartFrame* OutParts = nullptr,
		const AcTranslucencyFrame* SourceTranslucency = nullptr,
		AcTranslucencyFrame* OutTranslucency = nullptr,
		const AcAttachmentFrame* SourceAttachments = nullptr,
		AcAttachmentFrame* OutAttachments = nullptr,
		const FAcNativePaletteStamps* SourcePalettes = nullptr,
		FAcNativePaletteStamps* OutPalettes = nullptr);
	/**
	 * v128 nameplate roster (#2340) paired with the world frame FrameIndex (the header ReadFrame
	 * delivered): a seqlock-validated copy of the active buffer's roster, bounded by its count.
	 * False when the active buffer has moved past FrameIndex, the writer was mid-update, or the
	 * roster names another frame; the caller keeps its last roster for that tick.
	 */
	bool ReadNameplates(uint64 FrameIndex, AcNameplateFrame& Out) const;
	/** Background and sky particle transforms paired with the supplied world frame index. */
	bool ReadOriginalViewSky(uint64 FrameIndex, AcOriginalViewSky& OutBackground,
		AcOriginalViewSkyParticleFrame& OutParticles) const;
	uint32 ReadOriginalViewLandscapeRadius() const;
	/** Visible parts and texture substitutions paired with the supplied world frame index. */
	bool ReadOriginalViewEntities(uint64 FrameIndex, AcOriginalViewEntityFrame& Out,
		AcOriginalViewActorRoomFrame& OutActorRooms) const;
	const FAcNativeOriginalViewFrame* ReadNativeOriginalView(uint64 FrameIndex) const;
	const FAcNativeOriginalViewFrame* ReadNativePresentation(uint64 FrameIndex) const;
	TConstArrayView<AcCore::FTextureMapChange> ReadNativePartTextureChanges(uint64 FrameIndex, uint32 ObjectId) const;
	/** The copy behind ReadNameplates, static so it is unit-testable without a section. */
	static ACBRIDGE_API bool CopyPublishedNameplates(const AcBridgeFrame& Source,
		const AcNameplateFrame& SourceNameplates, uint64 FrameIndex, AcNameplateFrame& Out);
	/**
	 * Read the shared control block's magic + protocol version (for the connect-time
	 * contract check). Returns false if not connected; the outputs are then untouched.
	 * ReadFrame() also gates on these, but silently -- callers wanting a LOUD
	 * mismatch diagnostic (instead of a black screen) check via this first.
	 */
	bool GetControl(uint32& OutMagic, uint32& OutVersion) const;

	/** Read the process-unique bridge epoch from the validated v41+ extension directory. */
	ACBRIDGE_API bool GetBridgeEpoch(uint32& OutBridgeEpoch) const;

	/**
	 * The pid of the client process hosting the bridge (AcBridgeControl.writer_pid), used to
	 * locate the client's HWND for B1c input forwarding. Returns false if not connected or the
	 * writer pid is 0 (no bridge yet); OutPid is then untouched.
	 */
	bool GetWriterPid(uint32& OutPid) const;

	/**
	 * Copy the captured Decal overlay (protocol v15 AcOverlay) into Out, seqlock- +
	 * dirty-checked. Returns true and fills Out ONLY when a new overlay was read
	 * consistently: seq changed vs InOutLastSeq, AC_OVERLAY_PRESENT set, and the copy
	 * wasn't lapped. Returns false (Out untouched) if not connected, unchanged, not
	 * present, or lapped (retry next tick). InOutLastSeq is advanced to the seq read.
	 */
	bool ReadOverlay(uint32& InOutLastSeq, FAcOverlayFrame& Out) const;

	/** Copy a new v55 Original View descriptor from the primary mapping. */
	bool ReadLegacyFrameDescriptor(uint32& InOutLastSeq,
		FAcLegacyFrameDescriptorState& Out) const;

	/** Copy a new complete v59 cursor commit for the expected bridge epoch. */
	bool ReadCursorState(uint32& InOutLastSeq, uint32 ExpectedBridgeEpoch,
		FAcCursorCommit& Out) const;

	/** Validate and copy the exact descriptor-owned pixel slot. OutError is a
	 * bounded diagnostic category; no shared pointer escapes. */
	bool ReadLegacyFrame(const FAcLegacyFrameDescriptorState& Descriptor,
		uint32 ExpectedBridgeEpoch, uint32 ExpectedRequestSeq,
		uint32 AfterFrameSequence, FAcLegacyFrame& Out, FString& OutError) const;

	/**
	 * Copy the D3DService world markers (protocol v17 AcMarkers) into Out, seqlock- +
	 * dirty-checked exactly like ReadOverlay. Returns true and fills Out (with `count`
	 * markers, count possibly 0 = "all markers cleared") ONLY when the marker SET changed
	 * (seq advanced vs InOutLastSeq) and the copy wasn't lapped. Returns false (Out
	 * untouched) if not connected, unchanged, or lapped -- the caller keeps re-posing the
	 * markers it already has (they anchor to moving actors, so transforms update every tick
	 * regardless; only the set membership/visuals gate on this). InOutLastSeq advances to
	 * the seq read.
	 */
	bool ReadMarkers(uint32& InOutLastSeq, TArray<AcMarker>& Out) const;

	/**
	 * Drain one unambiguous play_script ring advance. First read, overrun, non-wrap
	 * backward motion, and reconnect baseline without emission and report a discontinuity;
	 * Effects extends accepted uint32 motion into its generation-scoped uint64 cursor.
	 */
	struct FScriptEventReadResult
	{
		uint32 SequenceBefore = 0;
		uint32 SequenceAfter = 0;
		uint32 Dropped = 0;
		bool bDiscontinuity = false;
		bool bValidWrap = false;
	};
	uint32 ReadScriptEvents(uint32& InOutLastSeq, TArray<AcScriptEvent>& Out,
		FScriptEventReadResult& OutResult) const;
	/** The read behind ReadScriptEvents over one ring (the bridge's, or a copy of the native session's). */
	static ACBRIDGE_API uint32 CopyScriptEvents(const AcScriptEvents& Ring, uint32& InOutLastSeq,
		TArray<AcScriptEvent>& Out, FScriptEventReadResult& OutResult);

	/**
	 * #2345 S2 (v134): drain the play-script-type ring (AcScriptTypeEvents) in [InOutLastSeq, seq) into Out,
	 * oldest first. The first read (InOutLastSeq == ~0u) baselines and consumes nothing; a lap or a backward seq
	 * (a bridge reload) resynchronizes and counts what was lost in OutDropped. Returns the events appended.
	 */
	uint32 ReadScriptTypeEvents(uint32& InOutLastSeq, TArray<AcScriptTypeEvent>& Out, uint32& OutDropped) const;
	/**
	 * The copy behind ReadScriptTypeEvents, static so it tests without a section: seq is re-read after the copy and
	 * a slot the writer may have overwritten meanwhile is dropped (counted), never delivered torn.
	 */
	static ACBRIDGE_API uint32 CopyScriptTypeEvents(const AcScriptTypeEvents& Ring, uint32& InOutLastSeq,
		TArray<AcScriptTypeEvent>& Out, uint32& OutDropped);

	/**
	 * Copy the player vitals (protocol v23 AcVitals) into Out, seqlock- + dirty-checked
	 * exactly like ReadMarkers. Returns true and fills Out ONLY when the vitals CHANGED
	 * (seq advanced vs InOutLastSeq) and the copy wasn't lapped -- including the transition
	 * to the INVALID state on logout (Out.bValid == false), which readers use to hide the
	 * HUD. Returns false (Out untouched) if not connected, unchanged, or lapped (retry next
	 * tick). InOutLastSeq advances to the seq read.
	 */
	bool ReadVitals(uint32& InOutLastSeq, FAcVitalsState& Out) const;

	/**
	 * Copy the target-selection state (protocol v28 AcSelection) into Out, seqlock- +
	 * dirty-checked exactly like ReadVitals. Returns true and fills Out ONLY when the selection
	 * CHANGED (seq advanced vs InOutLastSeq) and the copy wasn't lapped -- including the transition
	 * to UNKNOWN on logout (Out.bValid == false). Returns false (Out untouched) if not connected,
	 * unchanged, or lapped (retry next tick). InOutLastSeq advances to the seq read.
	 */
	bool ReadSelection(uint32& InOutLastSeq, FAcSelectionState& Out) const;

	/** Copy the v97 selection indicator on change, seqlock- and dirty-checked like ReadSelection.
	 *  A target with a non-finite color or sphere is copied as no target (fail closed). */
	bool ReadSelectionIndicator(uint32& InOutLastSeq, FAcSelectionIndicatorState& Out) const;

	/** Copy the v35 action bar on change. The complete mutually exclusive payload is validated and copied
	 * inside its independent seqlock; malformed ranges fail closed without consuming seq. */
	bool ReadActionBar(uint32& InOutLastSeq, FAcActionBarState& Out) const;
	void SetNativeSpellTab(uint32 Tab);
	bool SetNativeSelectedSpell(uint32 SpellId);
	bool SelectNativeSpellEndowment(uint32 Tab, uint32 ItemId);
	/**
	 * v146 (#3209): the spell-bar endowment (a wielded caster's spell), copied out when its seqlock moved past
	 * InOutLastSeq. False when unchanged or not readable now; a malformed publish is consumed and reads as none.
	 * Requests go through FAcBridgeInputWriter::SubmitSpellEndowmentRequest.
	 */
	bool ReadSpellEndowment(uint32& InOutLastSeq, FAcSpellEndowmentState& Out) const;

	/** Copy and structurally validate the v52 ADR 0017 P8 item shortcuts. */
	bool ReadItemShortcuts(uint32& InOutLastSeq, FAcItemShortcutState& Out) const;
	/** v135 (#2679): the active item cooldowns, when their seq moved past InOutLastSeq and they validate. */
	bool ReadItemCooldowns(uint32& InOutLastSeq, FAcItemCooldownsState& Out) const;

	/** Copy and structurally validate the v56 client-authored option snapshot. */
	bool ReadPlayerOptions(uint32& InOutLastSeq, FAcPlayerOptionState& Out,
		bool* OutRejected = nullptr) const;

	/** Copy one new retained ADR 0021 P4 terminal through its seqlock. */
	bool ReadPlayerOptionResult(uint32& InOutLastSeq,
		FAcPlayerOptionResultState& Out) const;

	/** Copy and structurally validate the current ADR 0034 Fellowship snapshot. */
	bool ReadSocial(uint32& InOutLastSeq, FAcSocialSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool HasCoreFellowship() const;

	/** Copy and structurally validate the ADR 0036 native title snapshot. */
	bool ReadTitles(uint32& InOutLastSeq, FAcTitleSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool HasCoreTitles() const;
	bool HasCoreHousing() const;
	bool HasCoreBook() const;
	bool HasCoreJournal() const;

	/** Copy and structurally validate the ADR 0039 native link snapshot. */
	bool ReadLinkStatus(uint32& InOutLastSeq, FAcLinkStatusState& Out,
		bool* OutRejected = nullptr) const;

	/** Copy and structurally validate the ADR 0038 authoritative housing snapshot. */
	bool ReadHousing(uint32& InOutLastSeq, FAcHousingSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	/** Copy and validate the passive v81 UST session. */
	bool ReadCraftingSession(uint32& InOutLastSeq, FAcCraftingSessionState& Out,
		bool* OutRejected = nullptr) const;

	/** Copy and structurally validate the v74 physical-marker Housing profile. */
	bool ReadHousingProfile(uint32& InOutLastSeq, FAcHousingProfileState& Out,
		bool* OutRejected = nullptr) const;
	/** Structurally validate and convert one consistent profile copy (the v111 owner name included). */
	static ACBRIDGE_API bool DecodeHousingProfile(const AcHousingProfileSnapshot& Copy,
		FAcHousingProfileState& Out);

	/** Copy and structurally validate the v76 authoritative UpdateHAR access record. */
	bool ReadHousingAccess(uint32& InOutLastSeq, FAcHousingAccessState& Out,
		bool* OutRejected = nullptr) const;

	/** Copy and structurally validate the independent Allegiance snapshot. */
	bool ReadAllegiance(uint32& InOutLastSeq,
		FAcAllegianceSnapshotState& Out, bool* OutRejected = nullptr) const;
	bool HasCoreAllegiance() const;

	/** Copy and structurally validate the independent v67 Friends snapshot. */
	bool ReadFriends(uint32& InOutLastSeq,
		FAcFriendsSnapshotState& Out, bool* OutRejected = nullptr) const;
	bool HasCoreFriends() const;

	/** Copy and structurally validate the independent v68 Squelch snapshot. */
	bool ReadSquelch(uint32& InOutLastSeq,
		FAcSquelchSnapshotState& Out, bool* OutRejected = nullptr) const;

	/** Copy and structurally validate the v69 learned-spell/effect snapshot. */
	bool ReadMagic(uint32& InOutLastSeq,
		FAcMagicSnapshotState& Out, bool* OutRejected = nullptr) const;
	/** One spell's definition from the native session's spell table, learned or not; false on the retail backend. */
	bool FindSpellDefinition(uint32 SpellId, FAcMagicSpellState& Out) const;
	bool HasCoreMagic() const;
	bool HasCoreSpellBars() const;

	/** Copy and structurally validate the v70 retained Contracts snapshot. */
	bool ReadJournal(uint32& InOutLastSeq,
		FAcJournalSnapshotState& Out, bool* OutRejected = nullptr) const;

	/** Copy and structurally validate the exact-schema player inventory graph.
	 * Malformed publishes are rejected without consuming InOutLastSeq, preserving
	 * the last complete process-owned snapshot. */
	bool ReadInventory(uint32& InOutLastSeq, FAcInventorySnapshotState& Out) const;
	/** Resolve displayed burden independently of the inventory graph's sequence. */
	FAcInventoryBurdenState ResolveInventoryBurden(uint32 PlayerIid, uint32 BridgeEpoch,
		const FAcInventoryBurdenState& InventoryBurden) const;

	/** Copy and structurally validate the v60 item-detail snapshot (ADR 0017 P9b1).
	 *  Independent of the inventory seq: appraising does not change the ownership
	 *  graph, so this must be read even when ReadInventory reports nothing new. */
	bool ReadItemDetails(uint32& InOutLastSeq, FAcItemDetailSnapshotState& Out) const;

	/** Copy and structurally validate the v43 external-container session. */
	bool ReadExternalContainer(uint32& InOutLastSeq,
		FAcExternalContainerSnapshotState& Out) const;

	/** Copy and structurally validate the v44 read-only vendor session. */
	bool ReadVendor(uint32& InOutLastSeq, FAcVendorSnapshotState& Out, bool& bOutSourceChanged) const;

	/**
	 * v144 (#3019): the secure trade session, copied out when its seqlock moved past InOutSeq. False when unchanged
	 * or not readable now (a malformed publish is consumed and reads as no trade). Requests go through
	 * FAcBridgeInputWriter::SubmitTradeRequest.
	 */
	bool ReadTradeSession(uint32& InOutSeq, FAcTradeSessionState& Out) const;

	/**
	 * v147 (#3225): retail's chess board, copied out when its seqlock moved past InOutSeq. False when unchanged or
	 * not readable now (a malformed publish is consumed and reads as unavailable). Requests go through
	 * FAcBridgeInputWriter::SubmitMiniGameRequest.
	 */
	bool ReadMiniGameSession(uint32& InOutSeq, FAcMiniGameSessionState& Out) const;

	/**
	 * v159 (#3987): the book retail's book window holds, copied out when its seqlock moved past InOutLastSeq. False
	 * when unchanged or not readable now (a malformed publish is consumed and reads as no window). Requests go through
	 * FAcBridgeInputWriter::SubmitBookRequest.
	 */
	bool ReadBookSession(uint32& InOutLastSeq, FAcBookSessionState& Out) const;

	/**
	 * v161 (#4010): the bridge's answer to the last inscription (FAcBridgeInputWriter::SubmitInscription). False before
	 * any answer, or when the mapping is not this protocol's.
	 */
	bool ReadInscriptionAnswer(FAcInscriptionAnswer& Out) const;

	/**
	 * v138 (#2902): the server's popups and yes/no questions in the bridge's ring, when it changed since
	 * InOutSeq (a coherent read updates InOutSeq). False when unchanged or not readable now. Answers go
	 * through FAcBridgeInputWriter::SubmitServerDialogResponse.
	 */
	bool ReadServerDialogs(uint32& InOutSeq, FAcServerDialogSnapshotState& Out) const;

	/**
	 * v182 (#5387): the retail client's UI layout state, when it changed since InOutSeq (a coherent read updates
	 * InOutSeq). False when unchanged or not readable now. Window moves go through
	 * FAcBridgeInputWriter::RequestRetailUiWindow.
	 */
	bool ReadRetailUiLayout(uint32& InOutSeq, FAcRetailUiLayoutSnapshot& Out) const;
	TUniquePtr<AcRetailChatSnapshot> ReadRetailChatHistory(uint32 Request, uint32 Player, uint32 Epoch) const;
	bool ReadRetailChatFilters(uint32 Player, uint32 Epoch, AcRetailChatFilters& Out) const;
	bool ReadRetailSpellFormulaSeed(uint32 Player, uint32 Epoch, uint32& OutSeed) const;
	/** Copy the retail client's current spellbook settings under their seqlock. */
	bool ReadRetailSpellbook(AcSpellbookSnapshot& Out) const;

	/**
	 * v139 (#2903): the barber session, when it changed since InOutSeq (a coherent read updates InOutSeq). False
	 * when unchanged or not readable now. Requests go through FAcBridgeInputWriter::SubmitBarberRequest.
	 */
	bool ReadBarberSession(uint32& InOutSeq, FAcBarberSessionState& Out) const;
	bool ReadNativeBarber(uint32& InOutSeq, FAcBarberSessionState& OutSession,
		FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState) const;

	/** Copy and structurally validate the v47 ADR 0018 character snapshot. */
	bool ReadCharacter(uint32& InOutLastSeq, FAcCharacterSnapshotState& Out) const;

	/**
	 * Copy a new v107 buff-split tail (#1926) through its own seqlock. False when it did not change
	 * or is mid-write; a malformed tail is consumed as not valid.
	 */
	bool ReadCharacterBuffSplit(uint32& InOutLastSeq, FAcCharacterBuffSplitState& Out) const;

	/** Copy one new retained terminal through its independent seqlock. */
	bool ReadCharacterOperationResult(uint32& InOutLastSeq,
		FAcCharacterOperationResultState& Out) const;

	/** Copy and structurally validate the v49 ADR 0020 pre-world roster. */
	bool ReadPreWorld(uint32& InOutLastSeq,
		FAcPreWorldSnapshotState& Out) const;

	/** Copy and validate the v50 client-authored creation option catalog. */
	bool ReadPreWorldCreationCatalog(uint32& InOutLastSeq,
		FAcPreWorldCreationCatalogState& Out) const;

	/** Copy and validate the v50 client-authored creation echo and preview. */
	bool ReadPreWorldCreationState(uint32& InOutLastSeq,
		FAcPreWorldCreationStateState& Out) const;

	/** Copy one new retained ADR 0020 terminal through its seqlock. */
	bool ReadPreWorldOperationResult(uint32& InOutLastSeq,
		FAcPreWorldOperationResultState& Out) const;

	/**
	 * Drain new semantic UI events (protocol v30 AcUiEvents) in [InOutLastSeq, seq) into one
	 * discriminated OutEvents array, preserving ring chronology across combat and appraisal records
	 * (unknown future types are skipped). Append-only ring with a monotonic cursor, exactly like
	 * ReadScriptEvents: a lap loses only the OLDEST events (counted in OutDropped). On the FIRST call
	 * (InOutLastSeq == ~0u) it baselines the cursor and consumes nothing (no stale replay on
	 * reconnect). Returns the total number of events appended (0 = none / not connected).
	 */
	uint32 ReadUiEvents(uint32& InOutLastSeq, TArray<FAcUiEvent>& OutEvents, uint32& OutDropped) const;
	/** Out of the world: drop the bridge's pending UI events; leave the native session's reader alone, keeping an
	 *  entry's first read (with its held server text, #5871) for the world. */
	ACBRIDGE_API void DrainUiEventsOutOfWorld(uint32& InOutLastSeq) const;

	/**
	 * Drain new sound-decision events (protocol v62 AcSoundEvents, ADR 0025 P2/P3) in
	 * [InOutLastSeq, seq) into Out (raw AcSoundEvent, appended). Like ReadScriptEvents this is an
	 * append-only ring with a monotonic cursor, and on the FIRST read of an epoch (InOutLastSeq ==
	 * ~0u) it baselines and consumes nothing. TWO hardenings the fire-and-forget script path lacks
	 * (ADR sec "Protocol and data boundaries"):
	 *   - the v62 EPOCH guard: AcSoundEvents carries an `epoch` (0 = reset in progress). A 0 epoch,
	 *     or an epoch change vs InOutEpoch (a bridge (re)load), re-baselines to the current seq
	 *     rather than replaying a stale/other-epoch ring.
	 *   - a ZERO-LOSS-DETECTABLE copy: seq (and epoch) are RE-READ after the copy; if the producer
	 *     lapped the oldest slot copied (SeqAfter - First >= MAX -- >= closes the store-before-bump
	 *     window) or a reset landed, the span may be torn, so it is DISCARDED and counted in
	 *     OutStats.ReaderDropped (never delivered possibly-mixed) -- Faithful requires the loss be
	 *     counted, not hidden.
	 * OutStats.FirstOrdinal is the ring ordinal of Out's first appended element (Out[i] has ordinal
	 * FirstOrdinal + i); the render-baseline split in PR-C keys on it. OutStats also carries the
	 * reader-side loss this drain (ReaderDropped) AND the producer's cumulative per-epoch counters
	 * (RingDropped/RingBackstop/RingNested) so the consumer sees producer-side transport loss +
	 * anomalies, not only what this reader missed. Returns the number of events appended (0 = none /
	 * re-baselined / not connected).
	 */
	uint32 ReadSoundEvents(uint32& InOutLastSeq, uint32& InOutEpoch, TArray<AcSoundEvent>& Out,
		FAcSoundRingStats& OutStats) const;

	/** Read only executed particle operations up to this world's paired cutoff.
	 * Returns false on a torn/stale read without changing the cursor. A stable
	 * unavailable channel returns bReady=false and bReset=true to revoke ownership. */
	bool ReadParticleEvents(const AcParticleFrame& Frame, FAcParticleEventCursor& Cursor,
		FAcParticleEventBatch& Out) const;
	bool ReadNativeParticleEvents(uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out, uint32& OutDropped) const;
	/** The native particle sequence when the current teleport began; a teleport's presentation world reads after it. */
	uint64 GetNativeTeleportParticleSequence() const;
	bool IsNativeParticleInstance(uint32 ObjectId, uint16 Instance) const;
	TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> GetNativePresentationAudit() const;
	/** Pure copied-input decoder, also used by the focused transport regressions. */
	static bool DecodeParticleEvents(const AcParticleEvents& Copy, const AcParticleFrame& Frame,
		FAcParticleEventCursor& Cursor, FAcParticleEventBatch& Out);

	/**
	 * Copy a coherent snapshot of the bridge-written AcAudioControl (protocol v62) into Out through
	 * its seqlock. Unlike the dirty-gated channels this returns the CURRENT control on EVERY call
	 * (the audio domain needs live readiness/generation each tick): Out.bValid is false only if not
	 * connected or the seqlock stayed odd across the bounded retries. The bridge is the sole writer.
	 */
	bool ReadAudioControl(FAcAudioControlState& Out) const;

	/** Copy and structurally validate the current v63 retail player-map snapshot. */
	ACBRIDGE_API bool ReadMapPlayer(FAcMapPlayerState& Out) const;
	/** Validate and copy one process-owned player-map snapshot. Exposed for the
	 * deterministic protocol proof; normal runtime callers use ReadMapPlayer. */
	static ACBRIDGE_API bool DecodeMapPlayerSnapshot(const AcMapPlayerSnapshot& Copy,
		FAcMapPlayerState& Out);

	/**
	 * Copy the teleport/load-handshake state (protocol v27 AcTeleport) into Out. Unlike the
	 * dirty-gated channels this returns the CURRENT state on every call (the reader needs the
	 * live "is a transition active" each tick, not just on change), seqlock-validated: returns
	 * false (Out untouched) only if not connected or the copy was lapped (retry next tick).
	 */
	bool ReadTeleport(FAcTeleportState& Out) const;

	/** The shared-section name EnsureOpen() actually opened (Global\ or Local\), or
	 * an empty string if not connected. For diagnostics -- which namespace won matters when
	 * chasing cross-context access failures. */
	const FString& OpenedName() const { return MappedName; }

	/** Counts the shared sections this reader has mapped: a new value means a new mapping, whose
	 * per-channel sequences are unrelated to the previous one's, even under a reused pid. */
	uint32 GetMappingGeneration() const { return MappingGeneration; }

	/** Whether the selected core source has published an inventory graph for this world. */
	bool HasCoreInventory() const { return CoreInventoryBridgeEpoch != 0; }
	bool HasCoreCharacter() const { return CoreCharacter.bValid; }
	bool HasCoreVendor() const { return CoreVendor.bValid; }
	bool HasCoreTrade() const { return CoreTrade.bValid; }

private:
	/** ReadSoundEvents' drain of one sound ring: the bridge's shared one, or (bAtomicCopy) a copy of the native
	 *  session's, taken under its lock, which has no concurrent writer and is read from a new epoch's start (#5819). */
	static uint32 ReadSoundRing(const AcSoundEvents& Ring, uint32& InOutLastSeq, uint32& InOutEpoch,
		TArray<AcSoundEvent>& Out, FAcSoundRingStats& OutStats, bool bAtomicCopy);

	/** A native frame's copy of the session's state, and the session's sound sequence it held: the sounds with
	 *  ordinals below SoundSequence (#5819). */
	struct FNativeFrameCopy
	{
		uint64 FrameIndex = 0;
		uint32 SoundSequence = 0;
	};
	static constexpr int32 NativeFrameCopyHistory = 64;
	/** The first native frame whose copy held the sound with Ordinal; one past the newest when none has yet; one
	 *  before the oldest kept when that is the first and older copies were dropped (bTruncated); 0 with no history. */
	static uint64 FindNativeFrameAt(const TArray<FNativeFrameCopy>& Copies, bool bTruncated, uint32 Ordinal);
	/** ReadMapPlayer on the native session: the player's cell from its frame (#7112). */
	bool ReadNativeMapPlayer(FAcMapPlayerState& Out) const;

	friend struct FAcSoundRingReadTestAccess;

	/** Automation tests attach a caller-owned shared block (AcSettingsVividTargetingTests.cpp). */
	friend struct FAcBridgeReaderTestAccess;
	friend class FAcMessageShadowComparison;
	friend class UAcMessageShadowDomain;
	friend class FAcNativeCharacterRawSkillTest;
	friend class FAcNativeMapPlayerTest;

	bool ReadBridgeInventory(uint32& InOutSequence, FAcInventorySnapshotState& Out,
		AcInventorySnapshot* OutRawSnapshot = nullptr, bool* bOutRejected = nullptr) const;
	bool ReadBridgeItemDetails(uint32& InOutSequence, FAcItemDetailSnapshotState& Out) const;
	bool ReadBridgeExternalContainer(uint32& InOutSequence, FAcExternalContainerSnapshotState& Out) const;
	static bool DecodeExternalContainerSnapshot(const AcExternalContainerSnapshot* Snapshot, uint32 BridgeEpoch,
		uint32& InOutSequence, FAcExternalContainerSnapshotState& Out);
	bool ReadBridgeItemCooldowns(uint32& InOutSequence, FAcItemCooldownsState& Out) const;
	bool ReadBridgeCharacter(uint32& InOutSequence, FAcCharacterSnapshotState& Out) const;
	bool ReadBridgeVitals(uint32& InOutSequence, FAcVitalsState& Out) const;
	bool ReadBridgeCharacterBuffSplit(uint32& InOutSequence, FAcCharacterBuffSplitState& Out) const;
	bool ReadBridgeSocial(uint32& InOutSequence, FAcSocialSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeAllegiance(uint32& InOutSequence, FAcAllegianceSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeFriends(uint32& InOutSequence, FAcFriendsSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeSquelch(uint32& InOutSequence, FAcSquelchSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeVendor(uint32& InOutSequence, FAcVendorSnapshotState& Out) const;
	bool ReadBridgeTradeSession(uint32& InOutSequence, FAcTradeSessionState& Out) const;
	static bool DecodeVendorSnapshot(const AcVendorSnapshot* Snapshot, uint32 BridgeEpoch,
		uint32& InOutSequence, FAcVendorSnapshotState& Out);
	/** The offers come from the two lists, not from the snapshot's fixed arrays. */
	static bool DecodeTradeSnapshot(const AcTradeSession& Snapshot, TConstArrayView<AcInventoryNode> SelfItems,
		TConstArrayView<AcInventoryNode> PartnerItems, FAcTradeSessionState& Out);
	bool ReadBridgeHousing(uint32& InOutSequence, FAcHousingSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeHousingProfile(uint32& InOutSequence, FAcHousingProfileState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadNativeHousing(uint32& InOutSequence, FAcHousingSnapshotState& Out) const;
	/** #5403: the native session's contract trackers as a journal snapshot, named from the portal's contract table. */
	bool ReadNativeJournal(uint32& InOutSequence, FAcJournalSnapshotState& Out) const;
	bool ReadNativeHousingProfile(uint32& InOutSequence, FAcHousingProfileState& Out) const;
	bool ReadNativeHousingAccess(uint32& InOutSequence, FAcHousingAccessState& Out) const;
	bool ReadBridgeHousingAccess(uint32& InOutSequence, FAcHousingAccessState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeBookSession(uint32& InOutSequence, FAcBookSessionState& Out) const;
	bool ReadBridgeJournal(uint32& InOutSequence, FAcJournalSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadBridgeTitles(uint32& InOutSequence, FAcTitleSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadMagicChannel(uint32& InOutSequence, FAcMagicSnapshotState& Out,
		bool* OutRejected = nullptr) const;
	bool ReadActionBarChannel(uint32& InOutSequence, FAcActionBarState& Out) const;

	void PublishCoreInventory(const AcCore::FShadowState& State, uint32 BridgeEpoch,
		TConstArrayView<FAcInventoryOrderChange> PendingChanges);
	bool RefreshRetailInventoryEnvelope(uint32 BridgeEpoch);
	void PublishCoreInventorySnapshot(AcInventorySnapshot& Projection, uint32 BridgeEpoch);
	static bool DecodeInventorySnapshot(const AcInventorySnapshot& Snapshot, uint32 BridgeEpoch,
		FAcInventorySnapshotState& Out);
	void ClearCoreInventory() { CoreInventoryBridgeEpoch = 0; }
	TUniquePtr<AcInventorySnapshot> CoreInventory;
	FAcInventoryBurdenState CoreInventoryBurden;
	TUniquePtr<AcInventorySnapshot> RetailInventoryEnvelope;
	uint32 RetailInventorySequence = 0;
	uint32 RetailInventoryBridgeEpoch = 0;
	uint32 CoreInventoryBridgeEpoch = 0;
	uint32 CoreInventorySequence = 0;

	void ClearCoreCharacter() { CoreCharacter.bValid = false; }
	FAcCharacterSnapshotState CoreCharacter;
	FAcCharacterBuffSplitState CoreCharacterSplit;
	uint32 CoreCharacterSequence = 0;

	void SampleRetailCommerce(uint32 BridgeEpoch);
	void PublishCoreCommerce(const AcCore::FShadowState& State);
	void PublishCoreVendor(const AcCore::FShadowState& State);
	void PublishCoreTrade(const AcCore::FShadowState& State);
	void ClearCoreCommerce();
	FAcVendorSnapshotState RetailVendor;
	FAcTradeSessionState RetailTrade;
	FAcVendorSnapshotState CoreVendor;
	FAcTradeSessionState CoreTrade;
	uint32 RetailVendorSequence = 0;
	uint32 RetailTradeSequence = 0;
	uint32 CommerceBridgeEpoch = 0;

	void SampleRetailFellowship(uint32 BridgeEpoch);
	void PublishCoreFellowship(const AcCore::FShadowState& State);
	void ClearCoreFellowship();
	FAcSocialSnapshotState RetailFellowship;
	FAcSocialSnapshotState CoreFellowship;
	uint32 RetailFellowshipSequence = 0;
	uint32 FellowshipBridgeEpoch = 0;

	void SampleRetailTitles(uint32 BridgeEpoch);
	void PublishCoreTitles(const AcCore::FShadowState& State);
	void ClearCoreTitles();
	FAcTitleSnapshotState RetailTitles;
	FAcTitleSnapshotState CoreTitles;
	uint32 RetailTitlesSequence = 0;
	uint32 TitlesBridgeEpoch = 0;

	void SampleRetailFriends(uint32 BridgeEpoch);
	void PublishCoreFriends(const AcCore::FShadowState& State);
	void ClearCoreFriends();
	FAcFriendsSnapshotState RetailFriends;
	FAcFriendsSnapshotState CoreFriends;
	uint32 RetailFriendsSequence = 0;
	uint32 FriendsBridgeEpoch = 0;

	void ClearCoreAllegiance();
	void SampleRetailAllegiance(uint32 BridgeEpoch);
	void PublishCoreAllegiance(const AcCore::FShadowState& State);
	FAcAllegianceSnapshotState RetailAllegiance;
	FAcAllegianceSnapshotState CoreAllegiance;
	uint32 RetailAllegianceSequence = 0;
	uint32 AllegianceBridgeEpoch = 0;

	void ClearCoreMagic();
	void SampleRetailMagic(uint32 BridgeEpoch);
	bool TryPublishCoreMagic(const AcCore::FShadowState& State, TOptional<uint32> PendingUpdateMs);
	void PublishCoreSpellBars(const AcCore::FPlayerStateActions& PlayerState);
	FAcMagicSnapshotState RetailMagic;
	FAcMagicSnapshotState CoreMagic;
	FAcActionBarState RetailSpellBars;
	FAcActionBarState CoreSpellBars;
	uint32 RetailMagicSequence = 0;
	uint32 RetailSpellBarsSequence = 0;
	uint32 MagicBridgeEpoch = 0;

	void PublishCoreHousing(const AcCore::FShadowState& State, uint32 BridgeEpoch);
	void ClearCoreHousing();
	uint32 GetCoreHouseSequence() const;
	uint32 GetCoreHouseProfileSequence() const;
	uint32 GetCoreHouseAccessSequence() const;
	FAcHousingSnapshotState CoreHouse;
	FAcHousingProfileState CoreHouseProfile;
	FAcHousingAccessState CoreHouseAccess;
	uint32 CoreHouseSequence = 0;
	uint32 CoreHouseProfileSequence = 0;
	uint32 CoreHouseAccessSequence = 0;

	void PublishCoreBook(const AcCore::FShadowState& State, uint32 BridgeEpoch);
	void ClearCoreBook();
	uint32 GetCoreBookSequence() const;
	TUniquePtr<FAcBookSessionState> CoreBook;
	uint32 CoreBookSequence = 0;
	uint32 SampledBookSequence = 0;
	uint64 SampledBookRevision = 0;
	uint32 BookBridgeEpoch = 0;

	void PublishCoreJournal(const AcCore::FShadowState& State, uint32 BridgeEpoch);
	void ClearCoreJournal();
	uint32 GetCoreJournalSequence() const;
	FAcJournalSnapshotState CoreJournal;
	uint32 CoreJournalSequence = 0;
	uint32 SampledJournalSequence = 0;
	uint32 SampledJournalActionSequence = 0;
	uint64 SampledJournalRevision = 0;
	uint32 JournalBridgeEpoch = 0;

	void* MappingHandle = nullptr;       // HANDLE to the file mapping
	const AcBridgeShared* Shared = nullptr;
	const UAcLobbyDomain* const NativeLobby;
	uint32 ReadNativeUiEvents(uint32& InOutLastSeq, TArray<FAcUiEvent>& OutEvents, uint32& OutDropped) const;
	/** ViewerSocietyMembership: the player's own int 281, for a character examine's Society row tone. */
	static void ProjectNativeUiEvents(TArrayView<FAcNativeUiEvent> NativeEvents, TArray<FAcUiEvent>& OutEvents,
		int32 ViewerSocietyMembership = 0);
	TUniquePtr<AcBridgeFrame> NativeFrame;
	// The session's last native frame copies, oldest first, for stamping its sounds with their frame (#5819).
	TArray<FNativeFrameCopy> NativeFrameCopies;
	bool bNativeFrameCopiesTruncated = false;
	// The native session's nameplate roster for NativeFrame (#5664).
	TUniquePtr<struct AcNameplateFrame> NativeNameplates;
	TUniquePtr<struct AcAttachmentFrame> NativeAttachments;
	// The native session's part fades for NativeFrame (#5673), stamped with its frame index.
	TUniquePtr<struct AcTranslucencyFrame> NativeTranslucency;
	// Its retained part poses (#5715), stamped the same way.
	TUniquePtr<struct AcAnimationPartFrame> NativeParts;
	TUniquePtr<FAcNativeOriginalViewFrame> NativeOriginalView;
	mutable bool bNativeOriginalViewRequested = false;
	FAcVitalsState NativeVitals;
	uint32 NativeVitalsSequence = 0;
	void RefreshNativeCharacter();
	TUniquePtr<FAcNativeCharacterData> NativeCharacterData;
	// The installed game's formula tables, read from its portal DAT once per DAT directory. The read (some 30 ms)
	// starts on a worker while the session waits at character select, so entering the world does not pay for it
	// on the frame portal space begins (#8623).
	void PrefetchNativeCharacterTables(const FString& DatDirectory);
	TSharedPtr<struct FAcCoreCharacterTables> NativeCharacterTables;
	FString NativeCharacterTableDirectory;
	UE::Tasks::TTask<TSharedPtr<struct FAcCoreCharacterTables>> NativeCharacterTableLoad;
	FString NativeCharacterTableLoadDirectory;
	uint32 NativeCharacterRevision = 0;
	void RefreshNativeTitles();
	uint32 NativeTitleRevision = 0;
	uint32 NativeTitleSequence = 0;
	friend class FAcNativeLogoutWorldSourceSyncTest;
	uint32 NativeEpoch = 0;
	uint32 NativeSpellTab = 0;
	mutable bool bNativeSpellBarChanged = false;
	/** #9506: the tabs are read in every stance, for a gamepad to put spells on. */
	mutable bool bNativeSpellTabsAlways = false;
	mutable TArray<FAcActionBarTabState> NativeSpellTabs;
	mutable FAcSpellEndowmentState NativeSpellEndowment;
	mutable uint32 NativeEndowmentSelectedTabs = 0;
	mutable uint32 NativeEndowmentSequence = 0;
	void UpdateNativeSpellEndowment(const struct FAcNativeSpellFavorites& Favorites) const;
	uint32 NativeInventoryRevision = 0;
	uint16 NativeTeleportStamp = 0;
	/** The frame ReadFrame last delivered (buffer, seq, frame index, destination); cleared on Close. */
	mutable uint32 LastReadBufferIndex = 0;
	mutable uint32 LastReadSeq = 0;
	mutable uint64 LastReadFrameIndex = 0;
	mutable const AcBridgeFrame* LastReadOut = nullptr;
	mutable const AcAnimationPartFrame* LastReadPartsOut = nullptr;
	mutable const AcTranslucencyFrame* LastReadTranslucencyOut = nullptr;
	mutable const AcAttachmentFrame* LastReadAttachmentsOut = nullptr;
	FString MappedName;                  // which production or explicit Harness section we opened
	uint32 MappingGeneration = 0;        // bumped on every successful map (GetMappingGeneration)
	mutable void* LegacyMappingHandle = nullptr;
	mutable const AcLegacyFrameShared* LegacyFrames = nullptr;
	mutable FString LegacyMappedName;
	bool EnsureLegacyFrameOpen(uint32 WriterPid, uint32 BridgeEpoch) const;
	FAcBridgeReaderScratch& GetScratch() const;
	mutable TUniquePtr<FAcBridgeReaderScratch> Scratch;
};
