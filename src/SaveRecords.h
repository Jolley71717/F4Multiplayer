#pragma once

// What the mod keeps in a save (src/game/SaveTable.h): F4SE's three calls. They come inside the save or the load, on its
// thread, and touch only the plugin's own records.
namespace SaveRecords
{
	void Install();

	// A load is done (main thread), before anything uses the records: a save made without the mod has those of the items
	// shared between players put back (game/SaveHistory.h).
	void AfterLoad();
}
