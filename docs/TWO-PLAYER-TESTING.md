# Testing with two players and coding agents

Most changes to `src/game` can only be proven in a game, and what the *other* player sees only with two. This is how to set
that up at home, with a person at each keyboard or with coding agents (Claude Code, Codex and the like) doing the work.

Start with the cheapest test that can prove the change.

1. The unit tests need no game (CONTRIBUTING.md, "Tests").
2. The [fast lane](FASTLANE.md) uses one real game, a local server, and the bot as the friend.
3. Two real games, as below, are for when it matters what the other player sees.

## What you need

- Two Windows PCs that can each run Fallout 4. A virtual machine with a graphics card of its own can be the second one.
- **Two Steam accounts, each with its own copy of Fallout 4.** One account can't play on two PCs at once, and a shared
  library needs a copy for each person playing.
- Both need the same game version, F4SE and Address Library, the same mods in the same order, and the same build of this mod.
- A test save on each PC. Copy your `Documents\My Games\Fallout4\Saves` folder somewhere safe first, because test runs write saves.

A person signs in to Steam on each PC and makes the two accounts friends. Never give an agent a password, a Steam Guard code
or a payment method. It needs none of them.

## Letting an agent drive a game

Set `bDevChannel = true` in `F4Multiplayer.ini` on each PC and restart the game. An agent on that PC can then read the game's
state and act in it:

```powershell
.\tools\devctl.ps1 status
.\tools\devctl.ps1 "net status"
```

[DEV-CHANNEL.md](DEV-CHANNEL.md) lists the commands. The channel answers only on the PC itself and wants the password the
game writes at every launch. Leave both as they are, and turn the channel off again when you are done.

`tools/input.ps1` presses real keys and moves the mouse. Use it wherever the test is about a menu, a prompt or a button,
since a command can work where the button doesn't.

## Two ways to split the work

**One agent for each PC.** One hosts and one joins. Give both the same written steps, and let them tell each other only
results, such as "I put 7 in the toolbox, what do you see?" Each reads its own game and its own log. This needs no connection between
the PCs beyond the game's.

**One agent for both PCs.** The agent runs on the host's PC and reaches the other over SSH with a key, never a password typed
by the agent. It forwards the other game's channel to a port of its own:

```powershell
ssh -N -L 7792:127.0.0.1:7790 <user>@<other PC>
```

`devctl.ps1` then talks to that game with `$env:F4MP_DEV_PORT = 7792` and that game's token in `$env:F4MP_DEV_TOKEN`.
Don't open the channel's port in a firewall or a router.

The scripts in `tools/rig` do this for the maintainer's own pair of machines and take only builds of the maintainer's own
pull requests, so expect to adapt them. The [plans](../tools/rig/plans) beside them are good examples of what to check.

## A run

1. Write down the steps and what each player must see, before you start.
2. Put the same build on both PCs and compare the two DLLs' hashes (`Get-FileHash`).
3. Host on one PC and join from the other, through Steam or by address ([INSTALL.md](../dist/INSTALL.md), "Playing without Steam").
   `net status` must say that both are in.
4. Play the steps with real movement and real menus. Check **both** games after each one.
5. Try it the other way round too. What the host does and what the friend does often take different code.
6. Read both logs (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`) for `[E]` lines.
7. Put your saves and settings back.

Test what the change touches, once. A test that fails through its own fault is mended, not run again until it passes.

Say in the pull request what you ran, on which commit, and what each player saw. "Not tested in a game" is a fine answer too.
Leave names, Steam ids and addresses out of the logs you attach. *Write a bug report* on the About page takes them out; look the
file over before you post it.

## Rules for the agents

- [AGENTS.md](../AGENTS.md) holds for them as well.
- Never build or run code from someone else's pull request before you have read it.
- One test at a time on a pair of PCs.
- Join only your own test session, never other players' games.
