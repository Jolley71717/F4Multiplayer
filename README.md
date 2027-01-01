# F4Multiplayer

Multiplayer mod for Fallout 4, built as an F4SE plugin using [CommonLibF4](https://github.com/Jolley71717/commonlibf4) (our fork of [Dear-Modding-FO4's](https://github.com/Dear-Modding-FO4/CommonLibF4), itself from [libxse's](https://github.com/libxse/commonlibf4)).

**Status:** alpha. Four players (or more, if the host allows it) share one world, over Steam, or by a typed address on a LAN or VPN. Each player keeps their own save. Friends see each other with their own face, gear and name. NPC AI is shared between games, and enemies can fight any player. Deaths, loot, pickups, doors, locks and side quests are synced, and so is the main story unless the host gives each player their own. See [INSTALL](dist/INSTALL.md) to play and [DESIGN](docs/DESIGN.md) for how it works.

## Want to help?

You don't have to be a programmer. Play it with a friend and [tell me what broke](https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml), or fix a line in your own [language](dist/lang).

The issues are sorted by how hard they are. [No code needed](https://github.com/Jolley71717/F4Multiplayer/issues?q=is%3Aissue+is%3Aopen+label%3A%22no+code+needed%22) is playing and telling us what happened. [Beginner](https://github.com/Jolley71717/F4Multiplayer/issues?q=is%3Aissue+is%3Aopen+label%3A%22level%3A+beginner%22) is small and self-contained, [intermediate](https://github.com/Jolley71717/F4Multiplayer/issues?q=is%3Aissue+is%3Aopen+label%3A%22level%3A+intermediate%22) needs some reading first, and [advanced](https://github.com/Jolley71717/F4Multiplayer/issues?q=is%3Aissue+is%3Aopen+label%3A%22level%3A+advanced%22) goes into the game's engine. Most have notes on where to look. Leave a comment so nobody else starts on the same thing. [CONTRIBUTING](CONTRIBUTING.md) shows how to build it, and your name stays on your work.

## How it's made

AI writes most of the code. Claude Code, Anthropic's coding agent, does the programming, and I run it the way I'd run any software project after more than 10 years as a software engineer. I decide what gets built, review the work and play it.

That doesn't mean it's thrown together. Every change goes through the same steps:

- A bug gets reproduced first, in two real copies of Fallout 4 playing together on two PCs.
- The fix goes on its own branch and pull request, and GitHub builds and tests it.
- About 4,000 automated tests run on every build. They include the real server with simulated players, and the loot rules run against a simulated game.
- Every pull request gets a separate code review before it merges, and any new commit means a new review.
- The same in-game test runs again to prove the fix. The test players walk, fight and open doors with real inputs. Nobody gets teleported to make a test pass.
- Releases go out as a test build first and have to pass a scripted run of the whole mod on both PCs, about 300 checks. Bigger releases have to pass it twice in a row.

All of it is public here: the code, every change and its review in the pull requests, and a [design document](docs/DESIGN.md) that explains how each part syncs and why. Over 700 changes have gone through this so far. If something breaks, the [bug form](https://github.com/Jolley71717/F4Multiplayer/issues/new/choose) is the quickest way to get it fixed. The Nexus page carries the same section.

**Berry Mentats.** Boost your Intelligence and see what's really alive inside your game. [Berry Mentats](https://github.com/Jolley71717/BerryMentats) is an F4SE plugin for mod authors that lets you watch the game's own code run and see what it's really doing. It grew out of the engine trace our in-game tests use, and it's free on [Nexus Mods](https://www.nexusmods.com/fallout4/mods/112580). You don't need it to play F4Multiplayer.

## Playing together

- [What is shared](docs/SYNCED.md): a list, system by system, of what is the same in every player's game, what
  each player keeps for themselves, and what isn't shared yet.
- [How friends appear](dist/INSTALL.md#how-friends-appear): each friend is a stand-in in your game, with their own
  face and the gear from their own save. You can't loot, trade with or talk to a stand-in.
- [How your stories can differ](dist/INSTALL.md#how-your-stories-can-differ): what every game shares, what stays
  each player's, and the host's choice between one shared story and each player's own.
- [New characters and alternate starts](dist/INSTALL.md#new-characters-and-alternate-starts): the Vault 111 opening
  is played alone; alternate-start mods are untried.
- Friends may have other mods, or the same ones in another order: what comes from a mod only one player has is left out in the other games. The F1 menu's *Compare mods* page names the mods that differ.

Newest: 0.17 lets you build, run and defend settlements together and shares about 80% of the game's quests with the host's *More quests* switch on; 0.17.1 is its fix release. Notes for each version are in [dist](dist) (`RELEASE-<version>.md`).

## Next release

How far along each feature and fix for the next release is. Click the picture for the full tracker, with a page for each item.

<a href="https://jolley71717.github.io/F4Multiplayer/">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://jolley71717.github.io/F4Multiplayer/tracker-dark.svg">
    <img alt="Next release progress: how many items are at each step from queued to shipped" src="https://jolley71717.github.io/F4Multiplayer/tracker-light.svg" width="840">
  </picture>
</a>

## Requirements

- Fallout 4 **1.11.240** (built and tested on the Steam version; without Steam you host and join by address, see [Playing without Steam](dist/INSTALL.md#playing-without-steam))
- Older versions are experimental: 1.11.169, 1.11.191 and 1.11.221. Only 1.11.191 has been played with two players, see [Older versions of the game](dist/INSTALL.md#older-versions-of-the-game)
- [F4SE](https://f4se.silverlock.org/) 0.7.9
- [Address Library for F4SE Plugins](https://www.nexusmods.com/fallout4/mods/47327) (1.11.240 version)

## Works with

To share a mod's content, everyone needs the same version of that mod.

Fallout 4 versions:

- **1.11.240** is fully supported.
- **1.11.191** is experimental. Two players have played it together.
- **1.11.169 and 1.11.221** are experimental. The mod loads, but nobody has tested them in co-op yet.
- **1.10.163 and 1.10.984** are not supported yet.

Other mods:

- **[America Rising 2](https://www.nexusmods.com/fallout4/mods/75767)** works in our tests. We played its first missions and a few later ones together, not the whole story.
- **Fallout 34** works in two-player co-op, tested by a player on 1.11.240. Its Fallout 3 and New Vegas quests and dialogue may not be shared yet ([#855](https://github.com/Jolley71717/F4Multiplayer/issues/855)).
- **[Workshop Plus](https://www.nexusmods.com/fallout4/mods/35005)** works from F4Multiplayer 0.40.3 on. On older versions, flying in workshop mode crashes the game in a session.
- **[Sim Settlements 2](https://www.nexusmods.com/fallout4/mods/47976)** partly works. Friends see the plots, but many buildings are still incomplete on their screen.
- **[New Equipment Overhaul (NEO)](https://www.nexusmods.com/fallout4/mods/65761)** has a known problem. Friends may see your character without armor.
- **[Fusion Vehicles](https://www.nexusmods.com/fallout4/mods/112130)** works from F4Multiplayer 0.46.0 on. Friends who have the mod too see the vehicle you drive and can ride along standing on it. From 0.49.0 they can also sit in its free seats, motorcycles included. They press the use button by a seat, and again to get out. They can't save until they are out.
- **Fallout: London** doesn't work yet, because it needs Fallout 4 1.10.163.

## Building

Needs Visual Studio 2022 (Desktop development with C++), Git, and [xmake](https://xmake.io) 3.0+.

```bat
git clone --recurse-submodules https://github.com/Jolley71717/F4Multiplayer
cd F4Multiplayer
xmake config -m releasedbg
xmake build
```

The plugin is written to `build/windows/x64/releasedbg/F4Multiplayer.dll`, next to the standalone server `F4MPServer.exe` and the test bot `F4MPBot.exe`. Copy the plugin to `Data/F4SE/Plugins/`, or set `XSE_FO4_MODS_PATH` (mod manager mods folder) or `XSE_FO4_GAME_PATH` and run `xmake install`. xmake fetches ENet; CommonLibF4 is the submodule. The Steamworks SDK is not needed: the plugin calls the game's own `steam_api64.dll` through a few hand-declared functions (`src/steam/SteamApi.cpp`).

On a Mac, the server and the bot build natively, and the plugin and the tests build for Windows with clang-cl: see [docs/misc/MAC.md](docs/misc/MAC.md).

`tools/package.ps1` builds the release zip in `dist/out/` from a committed tree, after the unit tests pass. It refuses a zip that names the build machine or its user. `tools/promote.ps1` turns a release candidate that held into the release (docs/RELEASING.md).

Logs are written to `Documents/My Games/Fallout4/F4SE/F4Multiplayer.log` (the last three launches are
kept as `F4Multiplayer.1.log` to `.3.log`). They name other players as `player N` and Steam accounts by
a short alias, and mask IP addresses.

## Tests

```bat
xmake build -y
build\windows\x64\releasedbg\F4MPTests.exe
```

`xmake build` builds the unit tests with everything else: the protocol, the session server (a fake transport drives a real server) and the parts of the plugin that need no game. `tools/soak.ps1` runs the standalone server with five bots that join, leave, crash and rejoin. `tools/soak.ps1 -Abuse` floods it with made-up kills, loot, pickups and claims and a bot rejoining in a loop, and checks the limits hold without touching an honest player. `xmake config --analyze=y` turns on the MSVC code analyser for our sources.

## Bugs, ideas and pull requests

- Something broke: [report a bug](https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml). The form asks for the version, host or joiner, how you were connected, your mod list, the steps, and the plugin log (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`) plus, if the game crashed, the mod's own `F4Multiplayer-crash-<date>_<time>.txt` from the same folder and, if you have a crash logger such as Addictol or Buffout 4, its crash log too (with a logger the mod's report may not be written). The plugin log leaves names, Steam ids and addresses out; older builds' logs, crash logs and screenshots may not, so check those before attaching. Attach the files themselves: links to download, file-sharing or paste sites won't be opened.
- Something you want: [propose an idea](https://github.com/Jolley71717/F4Multiplayer/issues/new?template=idea.yml).
- Help getting a session going: the [Nexus page's posts](https://www.nexusmods.com/fallout4/mods/109812?tab=posts).
- A change: see [CONTRIBUTING.md](CONTRIBUTING.md) for building, tests, style, the protocol version rule and the no-personal-data rule. The maintainer reviews every pull request.

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md). Not yet: building together at a friend's settlement that isn't the host's (at the host's, friends build, wire, scrap and store the host's pieces), and the radiant quests whose enemies are made on the spot (the Castle's defense, the refugees and High Ground). Misc quests are shared with the host's *More quests* switch, and escort, rescue and kill jobs are shared. Random attacks on the host's settlements are the host's: a friend's game never runs its own there. Preston's defense jobs are shared from the host only: a friend's game that takes the host's job holds back an attack of its own, and a friend's own job stays theirs.

## Privacy

The mod sends nothing to us or to anyone you don't play with. While you play together, your game sends the other
players in your session what they need to see you. That covers your character (its name, looks and gear, and what it
does in the world), your Steam display name, and your voice while you talk. It goes to them through Steam's
networking, or to the host's address or a server you chose when you join by address. Steam's own privacy policy covers
Steam's part.

The mod keeps its settings, logs and crash reports on your PC (see [INSTALL.md](dist/INSTALL.md), "Problems"). A bug
report is a file you attach yourself, and the mod takes names, Steam IDs, addresses and your Windows user name out of it
first. A friend you play with can ask for yours to go with theirs. It is sent only if you pick *Send* when asked, each
time, with the same things taken out first, through the session to that friend alone.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org)

The Windows files in a release (`F4Multiplayer.dll`, and `F4MPServer.exe` in the GitHub zip) are built by this
repository's GitHub Actions from the tagged source, and only those builds are signed. Signing starts with the first
release after SignPath accepts the project.

- Committers and reviewers: [Jolley71717](https://github.com/Jolley71717). Every change, from anyone, goes through a
  reviewed pull request, and an outside pull request is also vetted before it is built.
- Approvers: [Jolley71717](https://github.com/Jolley71717). Each signing request is approved by hand.

Privacy: see [Privacy](#privacy). Uninstalling: see [INSTALL.md](dist/INSTALL.md#uninstalling).

## Supporters

This project is free and always will be. If you'd like to help keep it going, you can sponsor it on [GitHub Sponsors](https://github.com/sponsors/Jolley71717) or donate through [PayPal](https://www.paypal.com/donate/?hosted_button_id=BY3XE6ENUHJLG). Thank you.

Sponsors at $3 a month or more can have their name listed here.

No one yet. Yours could be the first name here.

## License

GPL-3.0-or-later with the Modding and Linking exceptions; see [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).

Fallout 4 is a trademark of Bethesda Softworks LLC. F4Multiplayer is a free fan-made mod, not affiliated with or endorsed by Bethesda Softworks or ZeniMax Media.
