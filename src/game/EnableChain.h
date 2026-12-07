#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

// What to switch on so that a reference switched off here comes on, when a friend's game has it on (NpcSync::SwitchOn:
// their copy of the NPC runs; WorldSync: it died there). A reference with an enable parent (ExtraEnableStateParent: a
// quest's enable marker, an ambush's) is on or off as its parent is, and the engine ignores an enable of the reference
// itself: the console's `enable` (and Papyrus' Enable) returns at once for one with a parent, logging "Enable is being
// called on reference ... even though it has enable state parent ... This is not valid behavior and will be ignored."
// So the parent at the top of its chain is switched on instead, as the friend's game did: Gun Run's (DN083_Barney)
// stage 30 enables MirelurkQuestEnabler (000C3D6F), the parent of Salem's mirelurks, their ambush spots and eggs, in
// the game of the player who got there; in the other game each stayed off, the console's enable did nothing, and the
// friend fought a mirelurk nobody else could see (a Nexus report on 0.10.1). Kept free of the game so it can be tested.
namespace EnableChain
{
	// ExtraEnableStateParent's flags (the byte at +0x18 of the extra, after BSExtraData): bit 0, the reference is on
	// while its parent is off (as the engine reads it at +280D74: movzx eax, byte [rax+18h]; and al, 1).
	constexpr std::uint8_t OPPOSITE = 0x01;

	// How far up a chain is followed (a parent's parent ...). Vanilla chains are one or two links long.
	constexpr std::size_t MAX_DEPTH = 8;

	// How many references a chain's parents may switch between them (ExtraEnableStateChildren) for the top to be switched
	// on: Gun Run's marker switches 48 in Fallout4.esm. One that switches a whole scene or settlement is left alone.
	constexpr std::uint32_t MAX_CHILDREN = 64;

	// BGSSaveLoadGame's change flags for a form (what our save records as changed on it): bit 0, CHANGE_FORM_FLAGS. It
	// says only that some flag of the form was set since the game started, not that its enable state changed: the
	// engine records it for a reference it merely loads (TESObjectREFR::Load, +4F2760, sets an in-game form flag
	// through +313560, which records CHANGE_FORM_FLAGS whether or not anything changed), and for a change of any of seven
	// form flags. Saves bear it out: untouched persistent references whose only change is this bit, their flags as their
	// plugin has them. Salem's marker had it in a fresh game at Gun Run's stage 5, before any script touches it (stage 30
	// enables it), so every switch-on through it was refused.
	constexpr std::uint32_t CHANGE_FORM_FLAGS = 0x1;
	constexpr std::uint32_t CHANGES_UNKNOWN = 0xFFFFFFFF;  // the game's save bookkeeping wasn't there to ask

	// One link up a reference's chain, nearest first: its enable parent as the engine finds it here.
	//
	// The friend's NPC running proves only that the friend's chain is on, not that ours is off because our game is behind.
	// Ours may be off on purpose: a plugin only our game has hides a vanilla NPC behind a marker of its own that stays off
	// (sessions may have different mod lists), or our story is ahead and a quest of ours switched the scene's marker off
	// again. So a parent is switched on only if it is the game's own (official: made by Fallout4.esm or an add-on), from a
	// file the table of parents was made from (notCovered: the workshop add-ons weren't scanned), no quest or scene of the
	// game's own ever turns it off (storyTurnsOff, unless the only scripts that do are the marker's own reset script:
	// resetOnly), the top is off as its plugin has it (AsItsPluginLeftIt), and, with everyone on their own story, nothing
	// under it is a character of a story (storyCharacters).
	//
	// Up to 0.29.6 a link or a parent that any other plugin changed was refused too, and with it most of the ghoul packs of
	// a game with the Unofficial Patch, which touches many vanilla references and markers: the friend fought ghouls our
	// player never saw. A plugin that changes a vanilla record (overridden) is let through now; a parent a plugin made is
	// still refused (kUnofficial).
	enum class PluginState : std::uint8_t
	{
		kUnknown,  // not loaded with the game's data (a temporary reference, loaded with its cell): its plugin's state isn't known
		kOff,      // off when the game's data was loaded, before any save: its plugin has it off
		kOn,       // on then: its plugin has it on
	};

	struct Link
	{
		std::uint32_t parent = 0;                      // the parent's form id; 0: the engine has none it can find here (or it is deleted)
		bool          opposite = false;                // OPPOSITE: switching the parent on would switch the child off
		bool          parentOff = false;               // the parent is switched off here
		bool          official = false;                // the parent was made by one of the game's own files (Fallout4.esm, an add-on)
		bool          overridden = false;              // a plugin outside the game's own files changes the parent's record or the child's that names it (for the log)
		bool          storyTurnsOff = false;           // a script of the game's own turns the parent off somewhere (DisabledParents.h)
		bool          resetOnly = false;               // ... and every one that does is the parent's own reset script (DisabledParents::RESETS)
		bool          notCovered = false;              // the parent is from an official file DisabledParents.h wasn't made from
		std::uint32_t storyCharacters = 0;             // characters of a story (or references not found here) the parent switches, down
		                                               // through the markers under it: read only with everyone on their own story
		PluginState   plugin = PluginState::kUnknown;  // the parent's state as its plugin has it
		std::uint32_t changeFlags = CHANGES_UNKNOWN;   // what our save records as changed on the parent (CHANGE_FORM_FLAGS ...)
		bool          parentDead = false;              // the parent is an actor, dead here: it would come back as a corpse with its children
		std::uint32_t children = 0;                    // the references the parent switches here (ExtraEnableStateChildren)
		std::uint32_t waitingForStart = 0;             // characters the parent switches, down through the markers under it, that a quest
		                                               // of the game's own that never ran here needs alive to start (WorldSync::QuestWaitingToStart)
	};

	// Whether a parent that is off here is off as its plugin left it, not because our game switched it off: its plugin
	// has it off (the state it had when the game's data was loaded), or, where that isn't known (a reference not loaded
	// with the game's data: a temporary one, loaded with its cell), our save records no change of its flags at all.
	// The change flags alone can't tell (CHANGE_FORM_FLAGS): references the engine only loaded carry them. One its plugin
	// has on is refused whatever its change flags say (a disable made while the engine records no changes is one too):
	// off here and on in its plugin, a quest of ours or a script switched it off. One its plugin has off that our story
	// switched on and off again is not told apart here (nothing in the game records which way a reference was switched
	// before): the game's own scripts that ever turn a parent off are listed instead (storyTurnsOff).
	constexpr bool AsItsPluginLeftIt(const Link& a_link)
	{
		switch (a_link.plugin) {
		case PluginState::kOff:
			return true;
		case PluginState::kOn:
			return false;
		case PluginState::kUnknown:
			break;
		}
		return (a_link.changeFlags & CHANGE_FORM_FLAGS) == 0;
	}

	enum class Verdict
	{
		kSelf,         // no enable parent: the reference itself is switched on
		kParent,       // the parent at the top of the chain is switched on, and with it the reference
		kParentOn,     // the top of the chain is on here already: something else keeps it off; nothing done
		kOpposite,     // a link is the opposite way: its parent would have to go off; nothing done
		kNoParent,     // the engine names a parent it cannot find here; nothing done
		kTooDeep,      // a chain longer than MAX_DEPTH; nothing done
		kOwnStory,     // everyone on their own story, and a parent switches a character of a story too (or one not found here); nothing done
		kUnofficial,   // a parent made by a plugin outside the game's own files; nothing done
		kChanged,      // the top is off here but on in its plugin (or that isn't known and our save changed its flags): taken as our game having switched it off; nothing done
		kParentDead,   // a parent is a dead actor; nothing done
		kTooMany,      // the chain's parents switch more than MAX_CHILDREN references; nothing done
		kStoryTurnsOff,  // a quest, scene or other script of the game's own turns a parent off again somewhere (a quest's later stage): left to our own story; nothing done
		kNotCovered,     // a parent is from an official file the table of the game's scripts (DisabledParents.h) doesn't cover; nothing done
		kStartWaits,     // a parent also switches a character a quest that never ran here needs alive to start: that start switches it on; nothing done
	};

	struct Plan
	{
		Verdict       verdict = Verdict::kSelf;
		std::uint32_t target = 0;    // what is switched on (kSelf, kParent), else the link that stopped it, or 0
		std::uint32_t children = 0;  // the references the chain's parents switch here (when the walk got to the top)
		bool          overridden = false;              // a link or parent of the chain is changed by a plugin outside the game's own files (for the log)
		bool          atTop = false;                   // the walk got to the top: the two below are its, for the log
		std::uint32_t changeFlags = CHANGES_UNKNOWN;   // the top's change flags in our save
		PluginState   plugin = PluginState::kUnknown;  // the top's state as its plugin has it
	};

	// a_self: the reference; a_links: its chain upward, nearest first, ending with a parent that has none of its own (or
	// at the link that stops the walk: one the opposite way, or one whose parent cannot be found), at most MAX_DEPTH + 1
	// long (longer than MAX_DEPTH: too deep). With everyone on their own story (a_sharedStory false) a parent is switched
	// on only when nothing under it is a character of a story (storyCharacters): one marker often switches a whole scene,
	// characters of our own story among them, and the reference's own story check (RemoteEdits::MaySwitchOn) does not see
	// those. Up to 0.29.6 no parent was switched on at all then, the ghoul packs a trigger wakes among them.
	constexpr Plan Decide(std::uint32_t a_self, std::span<const Link> a_links, bool a_sharedStory)
	{
		if (a_links.empty()) {
			return { Verdict::kSelf, a_self };
		}
		if (a_links.size() > MAX_DEPTH) {
			return { Verdict::kTooDeep, 0 };
		}
		std::uint32_t children = 0;
		bool          overridden = false;
		const Link*   story = nullptr;       // the first link the table refuses (kNotCovered, kStoryTurnsOff): told once the top is known off
		const Link*   characters = nullptr;  // the first link with a character of a story under it (kOwnStory)
		const Link*   starts = nullptr;      // the first link with a character under it that a quest still has to start with (kStartWaits)
		for (const auto& link : a_links) {
			if (link.parent == 0) {
				return { Verdict::kNoParent, 0 };
			}
			if (link.opposite) {
				return { Verdict::kOpposite, link.parent };
			}
			if (link.parentDead) {
				return { Verdict::kParentDead, link.parent };
			}
			if (!link.official) {
				return { Verdict::kUnofficial, link.parent };
			}
			// A marker its plugin has off that a quest turns on at one stage and off at a later one (the airport's
			// Brotherhood, BoSAirportGuards): off here may be our story past it, the friend's game only behind. One from
			// an official file the table wasn't made from may be one too. One that only its own reset script turns off
			// (DefaultDisableRefOnLoadOrReset: a trigger's ambush, the ghouls of Boston Airport's subway) is off again at
			// the next reset of its cell whatever we do: switching it on changes nothing of our story.
			if (!story && (link.notCovered || (link.storyTurnsOff && !link.resetOnly))) {
				story = &link;
			}
			if (!starts && link.waitingForStart != 0) {
				starts = &link;
			}
			if (!characters && link.storyCharacters != 0) {
				characters = &link;
			}
			overridden = overridden || link.overridden;
			children += link.children;
		}
		// Only the top is read for on or off: the links below it are on or off as it is.
		const auto& top = a_links.back();
		const auto  at = [&](Verdict a_verdict) { return Plan{ a_verdict, top.parent, children, overridden, true, top.changeFlags, top.plugin }; };
		if (!top.parentOff) {
			return at(Verdict::kParentOn);
		}
		// A marker that also switches a character a quest of ours that never ran here needs alive to start (Automatron's
		// caravan: its marker switches Porter and Hurtz with the Mechanist's robots): switched on to kill one of the others, it
		// would let that character be killed too, and the quest could never start (GitHub #865). The quest's start switches
		// the marker on; the kills wait till then. Shared story or not.
		if (starts) {
			return { Verdict::kStartWaits, starts->parent };
		}
		if (story) {
			return { story->notCovered ? Verdict::kNotCovered : Verdict::kStoryTurnsOff, story->parent };
		}
		if (!a_sharedStory && characters) {
			return { Verdict::kOwnStory, characters->parent };
		}
		if (!AsItsPluginLeftIt(top)) {
			return at(Verdict::kChanged);
		}
		if (children > MAX_CHILDREN) {
			return at(Verdict::kTooMany);
		}
		return at(Verdict::kParent);
	}

	// Whether the plan switches something on.
	constexpr bool SwitchesOn(const Plan& a_plan)
	{
		return a_plan.verdict == Verdict::kSelf || a_plan.verdict == Verdict::kParent;
	}

	// For the log.
	constexpr std::string_view VerdictName(Verdict a_verdict)
	{
		switch (a_verdict) {
		case Verdict::kSelf:
			return "itself";
		case Verdict::kParent:
			return "its enable parent";
		case Verdict::kParentOn:
			return "nothing: its enable parent is on here already";
		case Verdict::kOpposite:
			return "nothing: its enable parent would have to go off";
		case Verdict::kNoParent:
			return "nothing: its enable parent is not found here";
		case Verdict::kTooDeep:
			return "nothing: its chain of enable parents is too long";
		case Verdict::kOwnStory:
			return "nothing: everyone is on their own story, and its enable parent also switches a character of a story (or a reference not found here)";
		case Verdict::kUnofficial:
			return "nothing: its enable parent was made by a plugin, not the game's own files";
		case Verdict::kChanged:
			return "nothing: our game seems to have switched its enable parent off (on in its plugin, or its plugin's state not known and our save changed its flags)";
		case Verdict::kParentDead:
			return "nothing: its enable parent is dead here";
		case Verdict::kTooMany:
			return "nothing: its enable parent switches too many references";
		case Verdict::kStoryTurnsOff:
			return "nothing: a quest or script of the game's own turns its enable parent off again later; left to our own story";
		case Verdict::kStartWaits:
			return "nothing: its enable parent also switches a character that a quest of ours, not started here, needs alive to start (that start switches it on)";
		case Verdict::kNotCovered:
			return "nothing: its enable parent comes from an official file this build's table doesn't cover";
		}
		return "?";
	}
}
