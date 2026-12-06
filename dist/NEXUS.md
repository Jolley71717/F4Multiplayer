# Nexus Mods page

What to paste into the Nexus mod page. New versions are uploaded by the `nexus-upload.yml` workflow, which sends
`F4Multiplayer-<version>-nexus.zip` (the zip without `F4MPServer.exe`) from the GitHub release: see
docs/RELEASING.md.

## Create draft

- **Mod name:** F4Multiplayer - Co-op over Steam
- **Category:** Gameplay
- **Short description** (about 240 characters: the field stores no more, whatever the form says):

War never changes. Who you fight it with does. This is co-op for Fallout 4. Host from the F1 menu and invite your friends through Steam. Everyone keeps their own save. It's still in alpha, so back up your saves.

## Description (BBCode)

```
[size=5][b]Co-op for Fallout 4[/b][/size]

War never changes. Who you fight it with does.

I wanted to play Fallout 4 with my friends, so I made this. One person hosts and the others join through Steam. Your friends show up in your world as their own characters, and you fight the same raiders together.

You can do quests together and build up the host's settlements as a team. If you go down, a friend has 45 seconds to get you back up. Everyone keeps their own save and character. It's four players by default, and the host can allow more.

Clentonium made a trailer for the mod. Thanks, Clentonium!
[youtube]M-0j-Ab9g2Q[/youtube]

[size=4][b]What you need[/b][/size]
[list]
[*]Fallout 4 version [b]1.11.240[/b]. The mod checks for this exact version.
[*][url=https://www.nexusmods.com/fallout4/mods/42147]F4SE[/url] 0.7.9
[*][url=https://www.nexusmods.com/fallout4/mods/47327]Address Library for F4SE Plugins[/url] (its 1.11.240 file)
[*]The same version of this mod for everyone in the session
[/list]
I build and test it on the Steam version of the game. Install it with Vortex or Mod Organizer 2, or unzip it into your Fallout 4 Data folder.

Try to run the same mods as your friends. Different mods can work, but anything from a mod only one of you has won't show up for the others.

[size=4][b]Getting started[/b][/size]
Everyone starts the game through F4SE and loads a save. The host presses F1 and picks [b]Host a session[/b]. Then invite your friends from the Steam overlay. A friend can also right-click you in their Steam friends list and pick Join Game.

If Steam opens the game for you from an invite, it opens without F4SE and the mod won't load. Close it and start it again with F4SE. Then join.

If someone can't use Steam, they can join by the host's address from the F1 menu. The [url=https://github.com/Jolley71717/F4Multiplayer/blob/main/dist/INSTALL.md#joining-by-address-without-steam-friends-on-a-lan-or-over-a-vpn]install guide[/url] explains how.

[size=4][b]It's an alpha[/b][/size]
Back up your saves before you play, or keep a separate save just for co-op. Some things aren't shared yet and you will run into bugs.

If something breaks, please tell me on GitHub with the [url=https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml]bug report form[/url]. Attach your log file. It's in Documents\My Games\Fallout4\F4SE and it's called F4Multiplayer.log. If the game crashed, there's a crash file in the same folder that I'd like to see too. A log from your friend's game helps too.

Updates come to Nexus in batches. GitHub gets each new build first.

[size=4][b]What I'm working on[/b][/size]
This picture shows how far along the next version is. Click it for the full tracker.
[url=https://jolley71717.github.io/F4Multiplayer/?from=nexus][img]https://jolley71717.github.io/F4Multiplayer/tracker-dark.png[/img][/url]
[url=https://jolley71717.github.io/F4Multiplayer/versions/index.html?from=nexus]Older versions and what changed in each[/url]

The GitHub page has the longer version of everything here.
[list]
[*][url=https://github.com/Jolley71717/F4Multiplayer/blob/main/docs/SYNCED.md]What's shared between games and what isn't yet[/url]
[*][url=https://github.com/Jolley71717/F4Multiplayer/blob/main/dist/INSTALL.md]Install guide and settings[/url]
[/list]
The mod is open source under GPL-3.0. The code is at [url=https://github.com/Jolley71717/F4Multiplayer]github.com/Jolley71717/F4Multiplayer[/url].
```

## Permissions

- Other user's assets: none used.
- Upload permission: do not upload to other sites (point to this page).
- Modification permission: yes, under GPL-3.0 (source must be shared).
- Conversion permission: no.
- Asset use permission: yes, with credit, under GPL-3.0.
- Credits: F4SE and CommonLibF4 (libxse), ENet, Address Library.

The changelog for each upload since 0.8.7 is `dist/NEXUS-<version>.txt` (one line per entry, what the upload
workflow sends).
