#pragma once

#include "QuestFacts.h"

#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Which scripts the quest classifier's walk can reach from a set of quests, read into the facts: the step between what the
// game's memory holds of each quest and a judged stage. Game-free, so that what the plugin runs in the game
// (src/game/QuestClassifierGame.cpp, the scripts from the game's resource loader) is what the tests run on the installed
// game's files (tests/QuestClassifierGameShapeTests.cpp).
namespace QuestReading
{
	using QuestFacts::Form;

	// What names a quest's scripts, as the game holds it.
	struct Sources
	{
		std::vector<std::string>               bound;            // the scripts bound to it
		std::vector<QuestFacts::StageFragment> fragments;        // its rows of the game's table of stage fragments
		std::vector<std::string>               fragmentScripts;  // the scripts those rows name, each once (Note fills it): seldom among the bound ones
		std::vector<std::string>               dialogueScripts;  // its scenes' and lines' fragment scripts
	};

	// a_sources.fragmentScripts from its rows, and every script of the quest into a_quest.scripts, so that one that could not
	// be read makes a verdict that reaches the quest unknown.
	void Note(Sources& a_sources, QuestFacts::Quest& a_quest);

	// A property of one of a quest's scripts, with the forms it holds. Two scripts may each have one of the same name: the same
	// forms are one property, different ones are in a_split and in a_properties no more, since what a function reads depends on
	// the script it is in. One that holds nothing says nothing.
	void Hold(QuestFacts::ByName<std::vector<Form>>& a_properties, std::set<std::string, QuestFacts::CaseLess>& a_split, std::string_view a_name, std::vector<Form> a_forms);

	// Reads a script's .pex by its name ("Fragments:Quests:QF_X"). None with a_why empty: there is no such file (the game's
	// natives); with a_why: there, but not read.
	using Load = std::function<std::optional<std::vector<std::byte>>(std::string_view a_name, std::string& a_why)>;

	// The scripts of the quests asked for, and from each script read, the scripts it names (its parent, its variables',
	// parameters' and locals' types, the scripts its static calls name, any script attached to one quest only and so that
	// quest's), the quests its code names by editor ID (a variable named as a quest, with or without a leading p) and the
	// quests a property of a quest reached holds, whatever its name: as the walk finds them.
	class Reader
	{
	public:
		struct Limits
		{
			std::size_t scripts = 8000;       // past it, a script is as one that could not be read
			std::size_t held = 256 << 20;     // bytes of facts, as AddScript counts them
			bool        values = true;        // a variable is named by the form it holds (Finish); off only to measure what that gives
		};

		Reader(QuestFacts::World& a_world, const std::map<Form, Sources>& a_sources, Limits a_limits);

		void Quest(Form a_quest);
		void Script(std::string_view a_name);

		// Reads until nothing is left or a_stop says to; a script not read for a limit or a_late's time is as one that could
		// not be read. a_refused: a script that was there but not read, and why.
		void Run(const Load& a_load, const std::function<bool()>& a_stop = {}, const std::function<bool()>& a_late = {},
			const std::function<void(std::string_view, std::string_view)>& a_refused = {});

		// After Run: each quest read gets its fragments from its rows of the game's table (what the game runs for a stage,
		// whatever the function is named); a scene's or line's script the walk could meet that was not read is unread; and
		// the facts are indexed. A property of a script that holds, for every quest, scene or line with that script, the same
		// quest, scene, the player or the player's faction is renamed in its code to what it holds (World::NameOf, PlayerRef,
		// PlayerFaction): the walk tells those by name, as the base game names them, and a mod may name them anything. A
		// whole-number variable nothing in its script writes is its number in the code: how most scripts name their timers.
		void Finish();

		const std::set<Form>& Quests() const { return _quests; }

		// scripts read; with no file; there but refused (too big, not a .pex, or past the bytes held); not tried for a limit
		std::size_t read = 0, missing = 0, failed = 0, skipped = 0;
		std::size_t held = 0;
		bool        late = false;  // stopped by a_late

	private:
		void Names(const Pex::Script& a_script);
		void Values(const QuestFacts::ByName<std::vector<Form>>& a_properties);
		void Rename();
		void Numbers();
		bool Extends(std::string a_type, std::string_view a_base) const;

		QuestFacts::World&                          _world;
		const std::map<Form, Sources>&              _sources;
		Limits                                      _limits;
		std::set<Form>                              _quests;  // whose scripts were asked for
		std::set<std::string, QuestFacts::CaseLess> _tried;
		std::deque<std::string>                     _todo;
		QuestFacts::ByName<Form>                    _byEditorId;
		// the properties of each quest's scenes' and lines' fragment scripts
		std::map<Form, std::vector<const QuestFacts::ByName<std::vector<Form>>*>> _held;
	};
}
