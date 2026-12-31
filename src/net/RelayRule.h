#pragma once

// Which Steam connections go through Valve's relays only, so that neither side is told the other's IP address: every one
// with a player who is not our Steam friend (a friend of a friend can join too), and all of them with bForceSteamRelay.
// Between Steam friends without it, Steam chooses as the player's own Steam settings say.
// Steam reads its setting once for a connection, as we first send to the host or accept a joiner, and holds it from then on
// (Steam::Reach and Steam's Accept set it right before). But a connection that broke is made again by Steam itself, by
// what is set at that moment: so a host who has let in one player who is no friend keeps to the relays until the next
// time they host, for friends who come later as well.
namespace RelayRule
{
	constexpr bool ForHost(bool a_forced, bool a_friend)
	{
		return a_forced || !a_friend;
	}

	class Hosting
	{
	public:
		void Start(bool a_forced) { relayOnly = a_forced; }
		// Whether this joiner's connection, asked about right before it is accepted, goes through the relays only.
		bool ForJoiner(bool a_friend)
		{
			relayOnly = relayOnly || !a_friend;
			return relayOnly;
		}

	private:
		bool relayOnly = false;
	};
}
