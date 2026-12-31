# Nexus Mods page

What to paste into the Nexus mod page. New versions are uploaded by the `nexus-upload.yml` workflow, which sends
`F4Multiplayer-<version>-nexus.zip` (the zip without `F4MPServer.exe`) from the GitHub release. See
docs/RELEASING.md.

## Create draft

- **Mod name:** F4Multiplayer - Co-op over Steam
- **Category:** Gameplay
- **Short description** (about 240 characters, because the field stores no more, whatever the form says):

War never changes. Who you fight it with does. Join a friend's Fallout 4 with a Steam invite or by address. 4 players or more, same enemies, loot, quests and settlements, revives, voice chat. Your save stays yours. Open source.

## Description (BBCode)

```
[size=5][b]Co-op for Fallout 4[/b][/size]

Finished the show? Go back to the Commonwealth, and bring a friend this time.

War never changes. Who you fight it with does.

Your friend kicks in the door of a raider camp. You cover them from the ridge. When they go down, you have 45 seconds to get to them and drag them back into the fight.

I wanted to play Fallout 4 with my friends, so I made this. One person hosts and the others join through Steam. Your friends show up in your world as themselves, with their own face, armor and weapons, and you fight the very same raiders, in the same place, with the same health.

[size=4][b]What you do together[/b][/size]
[list]
[*][b]Quests.[/b] Most of the game's quests are shared, DLC stories too, with the host's [b]More quests[/b] switch in the F1 menu. When one of you moves a quest on, everyone moves with it, and everyone gets the reward.
[*][b]Settlements.[/b] Build at the host's settlements as a team. What your friend places or wires shows up in your game as it goes up.
[*][b]Fights.[/b] Enemies go after any of you and kills count for everyone. Take a lethal hit and you go down instead of dying.
[*][b]A world that remembers.[/b] The host's PC keeps the shared world. The dead stay dead and the walls you built still stand.
[/list]
Your own game stays yours. Perks, SPECIAL, caps, inventory, gear and companions are each player's own. It's four players by default, and the host can allow more.

Clentonium made a trailer for the mod. Thanks, Clentonium!
[youtube]M-0j-Ab9g2Q[/youtube]

[size=4][b]What you need[/b][/size]
[list]
[*]Fallout 4 version [b]1.11.240[/b], the current Steam version. The older pre-update version isn't supported.
[*][url=https://www.nexusmods.com/fallout4/mods/42147]F4SE[/url] 0.7.9
[*][url=https://www.nexusmods.com/fallout4/mods/47327]Address Library for F4SE Plugins[/url] (its 1.11.240 file)
[*]The same version of this mod for everyone in the session
[/list]
Install with Vortex or Mod Organizer 2, or unzip it into your Fallout 4 Data folder.

[b]DLC and Creation Club.[/b] Content you both own stays in sync. Your load orders don't need to match, but anything only one of you has won't show up for the other. The F1 menu's Compare mods page shows what differs.

[size=4][b]Getting started[/b][/size]
Everyone starts the game through F4SE and loads a save. The host presses F1 and picks [b]Host a session[/b], then invites friends from the Steam overlay. A friend can also right-click the host in their Steam friends list and pick Join Game.

If Steam opens the game for you from an invite, it opens without F4SE and the mod won't load. Close it, start it with F4SE, then join.

Can't use Steam? You can join by the host's address from the F1 menu. The [url=https://github.com/Jolley71717/F4Multiplayer/blob/main/dist/INSTALL.md#joining-by-address-without-steam-friends-on-a-lan-or-over-a-vpn]install guide[/url] explains how.

[b]Controls.[/b] F1 menu, F6 player list, F7 teleport to a friend, F8 "over here!" ping, F10 where your friends are, F2 to F4 emotes, hold the mouse back button to talk.

[size=4][b]It's an alpha[/b][/size]
Back up your saves first, or keep a separate save for co-op. Some things aren't shared yet.
[list]
[*]Time follows the host, but weather doesn't always match yet, so you can get a storm your friend doesn't. It's fixed for 1.0 in [url=https://github.com/Jolley71717/F4Multiplayer/pull/921]#921[/url].
[*]Building is shared only at settlements the host owns. [url=https://github.com/Jolley71717/F4Multiplayer/issues/924]#924[/url]
[*]Borrowing a friend's parked power armor can cost the borrower a fusion core. [url=https://github.com/Jolley71717/F4Multiplayer/pull/919]#919[/url]
[*]A borrower can get stuck in the suit if the loan ends in a vertibird seat. [url=https://github.com/Jolley71717/F4Multiplayer/pull/922]#922[/url]
[*]To give a friend an item, drop it near them. Quest items, keys, notes and holotapes can't be given. [url=https://github.com/Jolley71717/F4Multiplayer/issues/925]#925[/url]
[/list]
The full list is on GitHub, in [url=https://github.com/Jolley71717/F4Multiplayer/blob/main/docs/SYNCED.md]what's shared and what isn't yet[/url].

If something breaks, tell me with the [url=https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml]bug report form[/url] and attach the file from F1 > About > [b]Write a bug report[/b], from both games if you can. After a crash, the mod writes one by itself. Updates come to Nexus in batches, and GitHub gets each build first.

[size=4][b]What I'm working on[/b][/size]
This picture shows how far along the next version is. Click it for the full tracker.
[url=https://jolley71717.github.io/F4Multiplayer/?from=nexus][img]https://jolley71717.github.io/F4Multiplayer/tracker-dark.png[/img][/url]
[url=https://jolley71717.github.io/F4Multiplayer/versions/index.html?from=nexus]Older versions and what changed in each[/url]

[size=4][b]How it's made[/b][/size]
Claude Code, Anthropic's coding agent, writes most of the code. I decide what gets built, review it and play it. Every fix is reproduced first in two real copies of the game, goes through its own pull request and a separate code review, and has to pass over 4,700 automated tests plus a scripted two-game run before it ships.

To see what the game itself is doing while we test, we made [url=https://www.nexusmods.com/fallout4/mods/112580]Berry Mentats[/url]. Boost your Intelligence and see what's really alive inside your game. It's an F4SE plugin for mod authors that lets you watch the game's own code run, and it's free. You don't need it to play.

Open source under GPL-3.0, at [url=https://github.com/Jolley71717/F4Multiplayer]github.com/Jolley71717/F4Multiplayer[/url].

If you're enjoying it, please endorse the mod. It really helps other people find it.
```

## Permissions

- Other user's assets: none used.
- Upload permission: do not upload to other sites (point to this page).
- Modification permission: yes, under GPL-3.0 (source must be shared).
- Conversion permission: no.
- Asset use permission: yes, with credit, under GPL-3.0.
- Credits: F4SE and CommonLibF4 (libxse, Dear-Modding-FO4), ENet, Address Library.

The changelog for each upload since 0.8.7 is `dist/NEXUS-<version>.txt` (one line per entry, what the upload
workflow sends).
