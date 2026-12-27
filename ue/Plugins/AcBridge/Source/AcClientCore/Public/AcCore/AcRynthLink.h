#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionMessages.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// RynthLink (https://github.com/tombohar/RynthLink, SPEC.md, protocol 1): the local TCP protocol a game client
// speaks to RynthHost, which runs RynthCore plugins (RynthAi) out of process. This is the engine-free half: the
// framing and the binary bodies. The native session's connection (AcClientNative) adds the socket, the JSON
// hello and the discovery file. Rules: re/wire/native-rynthlink.md.
namespace AcCore::RynthLink
{
	inline constexpr int Protocol = 1;
	// A frame is u32 length, u8 type, body; the length counts the type and the body.
	inline constexpr uint32_t MaxFrameLength = 16u * 1024u * 1024u;
	inline constexpr size_t FrameHeaderSize = 5;

	// Client to Rynth.
	inline constexpr uint8_t Hello = 0x01;
	inline constexpr uint8_t ServerMessage = 0x02;
	inline constexpr uint8_t Pose = 0x03;
	inline constexpr uint8_t ServerTime = 0x04;
	inline constexpr uint8_t Command = 0x05;
	inline constexpr uint8_t OwnAction = 0x06;
	inline constexpr uint8_t Selection = 0x07;
	// Panels (the "ui" capability).
	inline constexpr uint8_t UiView = 0x08;
	inline constexpr uint8_t UiInput = 0x09;
	// Late attach: the history a client kept, between these two empty frames.
	inline constexpr uint8_t ReplayBegin = 0x0A;
	inline constexpr uint8_t ReplayEnd = 0x0B;
	inline constexpr uint8_t ActionResult = 0x0C;
	// The client's camera (the "draw3d" capability, draft 0.5).
	inline constexpr uint8_t Camera = 0x0D;
	// Clicked map coordinate in chat (the "coordinate_click" capability): f64 ns, f64 ew (S and W negative).
	inline constexpr uint8_t CoordinateClick = 0x0F;

	// Rynth to client.
	inline constexpr uint8_t HelloAck = 0x81;
	inline constexpr uint8_t SendAction = 0x82;
	inline constexpr uint8_t Print = 0x83;
	inline constexpr uint8_t SendActionTracked = 0x84;
	inline constexpr uint8_t Select = 0xA0;
	// Movement (the "move" and "jump" capabilities).
	inline constexpr uint8_t Key = 0x90;
	inline constexpr uint8_t Autorun = 0x91;
	inline constexpr uint8_t Stop = 0x92;
	inline constexpr uint8_t Face = 0x93;
	inline constexpr uint8_t Jump = 0x94;
	inline constexpr uint8_t UiTexture = 0xB0;
	inline constexpr uint8_t UiFrame = 0xB1;
	// Shapes in the world (the "draw3d" capability, draft 0.5).
	inline constexpr uint8_t Draw3D = 0xC0;

	// The game action envelope (0xF7B1): u32 opcode, u32 sequence, u32 action type, payload.
	inline constexpr uint32_t GameActionOpcode = 0xF7B1;

	struct FFrame
	{
		uint8_t Type = 0;
		std::vector<uint8_t> Body;
	};

	struct FPrintRequest
	{
		uint32_t ChatType = 0;
		std::string Text;
	};

	AC_CORE_API void AppendFrame(std::vector<uint8_t>& Out, uint8_t Type, const uint8_t* Body, size_t Size);
	// POSE: u32 cell, f32 x y z, f32 qw qx qy qz, u8 onGround (33 bytes).
	AC_CORE_API void AppendPose(std::vector<uint8_t>& Out, const FObjectPosition& Position, bool bOnGround);
	AC_CORE_API void AppendServerTime(std::vector<uint8_t>& Out, double Seconds);
	AC_CORE_API void AppendSelection(std::vector<uint8_t>& Out, uint32_t ObjectId);
	// OWN_ACTION: u32 action type, payload.
	AC_CORE_API void AppendOwnAction(std::vector<uint8_t>& Out, uint32_t ActionType, const uint8_t* Payload, size_t Size);

	// A game action message the client sends (0xF7B1): its action type and payload, after the sequence.
	AC_CORE_API bool SplitGameAction(const uint8_t* Message, size_t Size, uint32_t& OutActionType,
		const uint8_t*& OutPayload, size_t& OutPayloadSize);

	AC_CORE_API bool DecodePrint(const std::vector<uint8_t>& Body, FPrintRequest& Out);
	AC_CORE_API bool DecodeObjectId(const std::vector<uint8_t>& Body, uint32_t& OutObjectId);

	// One of Rynth's movement frames (KEY to JUMP), its body checked. The fields each type uses:
	//   Key: Motion (AC's own motion command), bOn (down), bRun; Autorun: bOn; Stop: none
	//   Face: Degrees (0 = north, clockwise); Jump: Extent (0-1), Velocity (x right, y ahead, z up)
	struct FMoveRequest
	{
		uint8_t Type = 0;
		uint32_t Motion = 0;
		bool bOn = false;
		bool bRun = false;
		float Degrees = 0.0f;
		float Extent = 0.0f;
		FVector3 Velocity;
	};

	// False for a body of the wrong size or a value that is not a finite number. A jump's extent is clamped to 0-1.
	AC_CORE_API bool DecodeMove(uint8_t Type, const std::vector<uint8_t>& Body, FMoveRequest& Out);

	// The action types Rynth sends in SEND_ACTION and SEND_ACTION_TRACKED (SPEC.md "Action types", and the drop,
	// raises, train, recalls, vendor and trade actions draft 0.5 does not list). Any other type is refused.
	namespace ActionType
	{
		inline constexpr uint32_t MeleeAttack = 0x0008;
		inline constexpr uint32_t MissileAttack = 0x000A;
		inline constexpr uint32_t Talk = 0x0015;
		inline constexpr uint32_t PutItemInContainer = 0x0019;
		inline constexpr uint32_t GetAndWield = 0x001A;
		inline constexpr uint32_t Drop = 0x001B;
		inline constexpr uint32_t UseWithTarget = 0x0035;
		inline constexpr uint32_t Use = 0x0036;
		inline constexpr uint32_t RaiseVital = 0x0044;
		inline constexpr uint32_t RaiseAttribute = 0x0045;
		inline constexpr uint32_t RaiseSkill = 0x0046;
		inline constexpr uint32_t TrainSkill = 0x0047;
		inline constexpr uint32_t CastUntargeted = 0x0048;
		inline constexpr uint32_t CastTargeted = 0x004A;
		inline constexpr uint32_t ChangeCombatMode = 0x0053;
		inline constexpr uint32_t MergeStacks = 0x0054;
		inline constexpr uint32_t SplitToContainer = 0x0055;
		inline constexpr uint32_t Tell = 0x005D;
		inline constexpr uint32_t VendorBuy = 0x005F;
		inline constexpr uint32_t VendorSell = 0x0060;
		inline constexpr uint32_t RecallLifestone = 0x0063;
		inline constexpr uint32_t Identify = 0x00C8;
		inline constexpr uint32_t Give = 0x00CD;
		inline constexpr uint32_t StopViewingContents = 0x0195;
		inline constexpr uint32_t CancelAttack = 0x01B7;
		inline constexpr uint32_t QueryHealth = 0x01BF;
		inline constexpr uint32_t Emote = 0x01DF;
		inline constexpr uint32_t SoulEmote = 0x01E1;
		inline constexpr uint32_t TradeOpen = 0x01F6;
		inline constexpr uint32_t TradeClose = 0x01F7;
		inline constexpr uint32_t TradeAdd = 0x01F8;
		inline constexpr uint32_t TradeAccept = 0x01FA;
		inline constexpr uint32_t TradeDecline = 0x01FB;
		inline constexpr uint32_t TradeReset = 0x0204;
		inline constexpr uint32_t RecallHouse = 0x0262;
		inline constexpr uint32_t AnswerConfirmation = 0x0275;
		inline constexpr uint32_t RecallMansion = 0x0278;
		inline constexpr uint32_t Salvage = 0x027D;
		inline constexpr uint32_t RecallMarketplace = 0x028D;
		inline constexpr uint32_t RecallAllegianceHometown = 0x02AB;
	}

	// One of Rynth's actions, its payload checked. The fields each type uses, in payload order:
	//   attacks: Object (target), Second (height 1-3), Power (0-1)
	//   Talk, Emote, SoulEmote: Text; Tell: Text (message), Name (recipient)
	//   PutItemInContainer: Object (item), Second (container), Placement
	//   GetAndWield: Object (item), Second (equip mask); UseWithTarget: Object (source), Second (target)
	//   Use, Drop, Identify, QueryHealth, StopViewingContents: Object; CastUntargeted: Second (spell)
	//   raises: Object (vital, attribute or skill id), Second (XP); TrainSkill: Object (skill id), Second (credits)
	//   CastTargeted: Object (target), Second (spell); ChangeCombatMode: Second (1, 2, 4 or 8)
	//   MergeStacks: Object (from), Second (to), Amount; Give: Object (target), Second (item), Amount
	//   SplitToContainer: Object (stack), Second (container), Placement, Amount
	//   AnswerConfirmation: Object (type), Second (context), Third (1 yes, 0 no)
	//   Salvage: Object (tool), Items; CancelAttack and the recalls: none
	//   VendorBuy, VendorSell: Object (vendor), Items with Amounts; VendorBuy: Second (currency class, 0 for pyreals)
	//   TradeOpen: Object (player); TradeAdd: Object (item); TradeDecline, TradeReset, TradeClose: none
	//   TradeAccept: Object (partner), Items (the player's offer), PartnerItems: the trade as Rynth saw it
	struct FAction
	{
		uint32_t Type = 0;
		uint32_t Object = 0;
		uint32_t Second = 0;
		uint32_t Third = 0;
		int32_t Placement = 0;
		int32_t Amount = 0;
		float Power = 0.0f;
		// The server's stamp on the trade being accepted.
		double Stamp = 0.0;
		// The game's strings are Latin-1.
		std::string Text;
		std::string Name;
		std::vector<uint32_t> Items;
		std::vector<uint32_t> Amounts;
		std::vector<uint32_t> PartnerItems;
	};

	// The most items one Salvage action may name.
	inline constexpr uint32_t MaxSalvageItems = 100;
	// Rynth's own bounds: the lines of one vendor order, and the items on one side of a trade.
	inline constexpr uint32_t MaxVendorLines = 100;
	inline constexpr uint32_t MaxRynthTradeItems = 256;

	// Checks an action's payload against its type's layout: exact size, values in range, strings well formed
	// and not empty. False for an unknown type or a bad payload.
	AC_CORE_API bool DecodeAction(uint32_t Type, const uint8_t* Payload, size_t Size, FAction& Out);

	// SEND_ACTION: u32 action type, payload. SEND_ACTION_TRACKED: u32 id first.
	AC_CORE_API bool SplitSendAction(const std::vector<uint8_t>& Body, bool bTracked, uint32_t& OutId,
		uint32_t& OutActionType, const uint8_t*& OutPayload, size_t& OutPayloadSize);

	// ACTION_RESULT's status (SPEC.md "Action results").
	enum class EActionStatus : uint8_t
	{
		Accepted = 0,
		Busy = 1,
		Refused = 2,
		FailedToSend = 3,
	};

	// ACTION_RESULT: u32 id, u8 status, u32 code.
	AC_CORE_API void AppendActionResult(std::vector<uint8_t>& Out, uint32_t Id, EActionStatus Status, uint32_t Code);

	// True when Line's first word is one of Prefixes (ASCII case-insensitive): the prefix, then the end or a space.
	AC_CORE_API bool MatchesCommandPrefix(std::string_view Line, const std::vector<std::string>& Prefixes);

	// Panels (SPEC.md "Panels"): Rynth runs ImGui and sends its draw data; the client draws it and sends input back.
	namespace Ui
	{
		// UI_FRAME flags: a Rynth window is under the pointer (the click and the wheel are Rynth's), a text box or
		// window has the keyboard (keys are Rynth's), typed characters are wanted.
		inline constexpr uint8_t PointerCaptured = 1;
		inline constexpr uint8_t KeyboardCaptured = 2;
		inline constexpr uint8_t TextWanted = 4;
		// The most draw lists a frame may carry (ImGui has one per window, and a few of its own); more is a bad frame.
		inline constexpr uint32_t MaxDrawLists = 4096;
		// The font atlas's texture id.
		inline constexpr uint64_t FontAtlas = 1;
		// UI_INPUT event kinds.
		inline constexpr uint8_t MousePosition = 1;
		inline constexpr uint8_t MouseButton = 2;
		inline constexpr uint8_t Wheel = 3;
		inline constexpr uint8_t KeyEvent = 4;
		inline constexpr uint8_t Character = 5;
		inline constexpr uint8_t FocusLost = 6;
	}

	// UI_TEXTURE: bSet with the size and straight-alpha RGBA, or a delete.
	struct FUiTexture
	{
		uint64_t Id = 0;
		bool bSet = false;
		uint16_t Width = 0;
		uint16_t Height = 0;
		std::vector<uint8_t> Rgba;
	};

	struct FUiVertex
	{
		float X = 0.0f;
		float Y = 0.0f;
		float U = 0.0f;
		float V = 0.0f;
		// Straight alpha, not premultiplied.
		uint8_t R = 0;
		uint8_t G = 0;
		uint8_t B = 0;
		uint8_t A = 0;
	};

	// Draw ElementCount indices from IndexOffset, each plus VertexOffset, clipped to the rectangle.
	struct FUiCommand
	{
		float ClipX0 = 0.0f;
		float ClipY0 = 0.0f;
		float ClipX1 = 0.0f;
		float ClipY1 = 0.0f;
		uint64_t Texture = 0;
		uint32_t VertexOffset = 0;
		uint32_t IndexOffset = 0;
		uint32_t ElementCount = 0;
	};

	struct FUiDrawList
	{
		std::vector<FUiVertex> Vertices;
		std::vector<uint16_t> Indices;
		std::vector<FUiCommand> Commands;
	};

	struct FUiFrame
	{
		uint32_t Sequence = 0;
		uint8_t Flags = 0;
		std::vector<FUiDrawList> Lists;
	};

	// False for a body of the wrong size: a texture's pixels must be exactly width x height x 4 bytes.
	AC_CORE_API bool DecodeUiTexture(const std::vector<uint8_t>& Body, FUiTexture& Out);
	// False for a body of the wrong size, more than Ui::MaxDrawLists lists, or a command whose indices or vertices
	// fall outside its list (the draw would read past them).
	AC_CORE_API bool DecodeUiFrame(const std::vector<uint8_t>& Body, FUiFrame& Out);
	// UI_VIEW: the area in pixels, the DPI scale (1 = 96 dpi) and whether the panels show.
	AC_CORE_API void AppendUiView(std::vector<uint8_t>& Out, float Width, float Height, float Scale, bool bVisible);
	// UI_INPUT events, appended to one frame's event list; AppendFrame(Out, UiInput, ...) sends them.
	AC_CORE_API void AppendUiMousePosition(std::vector<uint8_t>& Events, float X, float Y);
	AC_CORE_API void AppendUiMouseButton(std::vector<uint8_t>& Events, uint8_t Button, bool bDown);
	AC_CORE_API void AppendUiWheel(std::vector<uint8_t>& Events, float DeltaX, float DeltaY);
	AC_CORE_API void AppendUiKey(std::vector<uint8_t>& Events, uint16_t VirtualKey, bool bDown);
	AC_CORE_API void AppendUiCharacter(std::vector<uint8_t>& Events, uint32_t Codepoint);
	AC_CORE_API void AppendUiFocusLost(std::vector<uint8_t>& Events);
	// Multiplies a frame's vertices and clip rectangles by Factor, for a client that draws them larger than Rynth does.
	AC_CORE_API void ScaleUiFrame(FUiFrame& Frame, float Factor);
	// Multiplies the pointer positions in a list of UI_INPUT events by Factor; an unknown event ends the reading there.
	AC_CORE_API void ScaleUiPointer(std::vector<uint8_t>& Events, float Factor);

	// Shapes in the world (SPEC.md "Shapes in the world"): points in one landblock's frame, D3D axes (X east, Y up,
	// Z north), metres from its south-west corner.
	namespace Shapes
	{
		inline constexpr uint8_t Line = 1;
		inline constexpr uint8_t Ring = 2;
		inline constexpr uint8_t Triangle = 3;
		// Rynth's own limits; past them a DRAW3D's extra shapes of that kind are dropped.
		inline constexpr uint32_t MaxRings = 256;
		inline constexpr uint32_t MaxLines = 512;
		inline constexpr uint32_t MaxTriangles = 8192;
	}

	// One shape. Values by kind: Line x1 y1 z1 x2 y2 z2 thickness; Ring x y z radius thickness height (a flat band on
	// the ground with a wall of that height); Triangle x1 y1 z1 x2 y2 z2 x3 y3 z3, filled.
	struct FShape3D
	{
		uint8_t Kind = 0;
		// 0xAARRGGBB.
		uint32_t Argb = 0;
		float Values[9] = {};
	};

	// DRAW3D: everything to draw now, in place of the last set; no shapes clears them.
	struct FDraw3D
	{
		// 0xXXYY0000 (XX east-west, YY north-south), the frame the points are in; 0 when there are no shapes.
		uint32_t Landblock = 0;
		std::vector<FShape3D> Shapes;
	};

	// False for a body too short for its header. A kind this client does not know, or a shape cut short, ends the
	// reading there (the shapes before it are kept, as the spec says); a shape with a value that is not a finite
	// number is skipped, and shapes past a kind's limit are dropped.
	AC_CORE_API bool DecodeDraw3D(const std::vector<uint8_t>& Body, FDraw3D& Out);
	// CAMERA: the landblock the matrix is relative to, the view-projection for row vectors in that landblock's
	// frame (clip = [x y z 1] x M, row by row, clip depth 0 to w), and the view's size in pixels.
	AC_CORE_API void AppendCamera(std::vector<uint8_t>& Out, uint32_t Landblock, const float (&ViewProjection)[16],
		float Width, float Height);
	// COORDINATE_CLICK: f64 north-south, f64 east-west (16 bytes; N/E positive, S/W negative).
	AC_CORE_API void AppendCoordinateClick(std::vector<uint8_t>& Out, double NorthSouth, double EastWest);

	// Splits the bytes Rynth sends into frames.
	class FFrameReader final
	{
	public:
		enum class EStatus : uint8_t
		{
			Frame,
			NeedMore,
			// A length of zero or past MaxFrameLength: the connection is broken and must be closed.
			Malformed,
		};

		AC_CORE_API void Append(const uint8_t* Bytes, size_t Size);
		AC_CORE_API EStatus Next(FFrame& Out);
		AC_CORE_API void Reset();
		size_t GetBufferedBytes() const { return Buffer.size() - Consumed; }

	private:
		std::vector<uint8_t> Buffer;
		size_t Consumed = 0;
	};
}
