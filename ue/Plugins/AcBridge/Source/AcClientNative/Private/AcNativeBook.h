#pragma once

#include "AcCore/AcBookActions.h"
#include "AcNativeApproachRange.h"
#include "AcNativeBookSnapshot.h"
#include "Containers/Map.h"
#include "Templates/Function.h"

#include <optional>

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
	struct FShadowBook;
}

// The transport thread owns the book, its selection and the unanswered wire requests.
class FAcNativeBook final
{
public:
	using FSend = TFunctionRef<bool(AcCore::EBookActionType, uint32, int32, std::string_view)>;

	bool IsWaitingForContents(uint32 BookId) const;
	void ExpectUse(uint32 BookId, double Deadline);
	void Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message, double Now);
	void CheckRange(const AcCore::FShadowState& World, AcCore::FPlayerMovement& Player,
		const AcCore::FPlayerMovementSnapshot& Movement, double Now);
	void Tick(double Now, FSend Send);
	void Apply(const FAcNativeBookCommand& Command, FSend Send);
	const FAcNativeBookSnapshot& GetSnapshot() const { return Snapshot; }
	uint32 GetRevision() const { return Revision; }

private:
	struct FReply
	{
		AcCore::EBookActionType Action = AcCore::EBookActionType::Contents;
		uint32 Generation = 0;
		int32 Page = -1;
		// Timed reads reserve their slot after expiry. A delete has no deadline because the page indices
		// are uncertain until the reply arrives or the viewer closes.
		double Deadline = 0.0;
		int32 TargetPage = -1;
	};

	void Open(const AcCore::FShadowState& World, const AcCore::FShadowBook& Wire);
	void Select(int32 Page);
	void Request(AcCore::EBookActionType Action, int32 Page);
	bool SavePage(const FAcNativeBookCommand& Command, FSend Send);
	void ObserveContents(const AcCore::FShadowState& World, const AcCore::FBookEvent& Event, double Now);
	void ObservePageReply(const AcCore::FShadowState& World, const AcCore::FBookEvent& Event);
	void CompleteAdd(const AcCore::FShadowState& World, int32 Page);

	FAcNativeBookSnapshot Snapshot;
	FAcNativeApproachRange RangeCheck;
	std::optional<double> ApproachRangeMeters;
	TMap<uint32, FReply> Replies;
	std::optional<FReply> Requested;
	uint32 Revision = 0;
	uint32 ExpectedUse = 0;
	double UseDeadline = 0.0;
};
