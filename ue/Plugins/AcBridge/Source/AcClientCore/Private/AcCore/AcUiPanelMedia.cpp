#include "AcCore/AcUiPanel.h"

#include <algorithm>

// The media machine (re/wire/ui-panels.md "States and media").
namespace AcCore
{
	size_t FUiPanel::CountMedia(const FUiLayoutState& Source)
	{
		return Source.Media.empty() ? Source.Images.size() : Source.Media.size();
	}

	FUiLayoutMedia FUiPanel::GetMedia(const FUiLayoutState& Source, size_t Index)
	{
		if (!Source.Media.empty())
		{
			return Source.Media[Index];
		}
		FUiLayoutMedia Entry;
		Entry.File = Source.Images[Index].File;
		Entry.DrawMode = Source.Images[Index].DrawMode;
		return Entry;
	}

	void FUiPanel::RunMedia(size_t Node, const FUiLayoutState& Source)
	{
		Nodes[Node].MediaSource = &Source;
		Nodes[Node].MediaNext = 0;
		Nodes[Node].bMediaWaiting = false;
		PlayMedia(Node);
	}

	// Retail's MediaMachine: entries play in order until a pause, which resumes on the panel's media clock. An
	// image shows (file 0 clears it); a state entry changes the element's state when it is taken (retail rolls
	// against its probability: the core takes it at 1 and above). The pause uses its minimum (retail rolls
	// between the minimum and the maximum, which the DATs set equal).
	void FUiPanel::PlayMedia(size_t Node)
	{
		while (Nodes[Node].MediaSource && Nodes[Node].MediaNext < CountMedia(*Nodes[Node].MediaSource))
		{
			const FUiLayoutState* Source = Nodes[Node].MediaSource;
			const FUiLayoutMedia Entry = GetMedia(*Source, Nodes[Node].MediaNext++);
			switch (Entry.Kind)
			{
			case EUiMediaKind::Image:
				Nodes[Node].bHasImage = Entry.File != 0;
				Nodes[Node].Image = {Entry.File, Entry.DrawMode};
				Nodes[Node].Surface = nullptr;
				break;
			case EUiMediaKind::Pause:
				if (Entry.MinimumSeconds > 0.0f)
				{
					Nodes[Node].MediaResumeAt = MediaClock + Entry.MinimumSeconds;
					Nodes[Node].bMediaWaiting = true;
					return;
				}
				break;
			case EUiMediaKind::State:
				if (Entry.Probability >= 1.0f)
				{
					ChangeState(Node, Entry.StateId);
					// A state with media of its own restarted the machine, which has played that already.
					if (Nodes[Node].MediaSource != Source)
					{
						return;
					}
				}
				break;
			}
		}
		Nodes[Node].bMediaWaiting = false;
	}

	bool FUiPanel::AdvanceMedia(double Now)
	{
		MediaClock = std::max(MediaClock, Now);
		bool bChanged = false;
		for (size_t Node = 0; Node < Nodes.size(); ++Node)
		{
			if (Nodes[Node].bMediaWaiting && Nodes[Node].MediaResumeAt <= MediaClock)
			{
				Nodes[Node].bMediaWaiting = false;
				PlayMedia(Node);
				bChanged = true;
			}
		}
		return bChanged;
	}

	bool FUiPanel::IsMediaWaiting() const
	{
		return std::any_of(Nodes.begin(), Nodes.end(), [](const FNode& Node) { return Node.bMediaWaiting; });
	}
}
