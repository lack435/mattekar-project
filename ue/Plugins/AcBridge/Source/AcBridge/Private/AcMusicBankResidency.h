#pragma once

#include "Containers/ArrayView.h"

class IMappedFileRegion;

// #4807: keeps the music bank's mapped recordings in RAM, so the audio render thread never waits on
// the disk for a note. A mapped page is clean and file-backed: under memory pressure Windows drops it
// first, and on a slow or busy drive the fault that brings it back can outlast a mixer callback.
//
// Reads the regions in with large I/Os, raises the process's working-set quota by their size and
// locks them. Returns the bytes it added to the quota, for UnpinAcMusicBankPages. Where the platform
// cannot lock (or Windows refuses the quota), it only touches the pages so they are resident at load,
// and returns 0.
int64 PinAcMusicBankPages(TConstArrayView<IMappedFileRegion*> Regions);

// Gives back what PinAcMusicBankPages added, once its regions are unmapped (unmapping drops the locks).
void UnpinAcMusicBankPages(int64 PinnedBytes);
