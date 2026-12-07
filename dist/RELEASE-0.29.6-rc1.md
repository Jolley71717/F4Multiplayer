A test build of 0.29.6, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.29.6

Players on 0.29.x can play together. Hosts should update first.

## Security

This update is for joining by address, the way you play when you forward a port or use a tunnel like Tailscale instead of a Steam invite. Steam invites were never open to strangers, so if you only play through Steam nothing changes for you. If you host by address, update before your next session.

Before this update, the following could happen when you played by address, and now it can't.
- Someone who found your open port could keep guessing your session password. Now each wrong guess makes that address wait longer before the next one counts, up to ten minutes a guess.
- Your game sent your own password, as you typed it, to the server you joined. Now your game only proves it knows the password, and a server you join by address only ever gets the password you typed for it, never your own.
- A joiner coming in through a tunnel on the host's own PC was treated as the host and skipped the password and the host's approval. Now they are asked like any other joiner.
- A banned player could come back from the same address with a new identity. A ban now holds their address too, until the host's game closes.
- A joiner could fill the session's mod list with made-up names so later friends couldn't join. A joiner now adds at most 64 new mods to it.

The host's game also reads nothing from a joiner except their hello until they are let in.

## New

- Hosts can list the addresses allowed to join, under Host controls > Allowed addresses (or sAllowedAddresses in the ini, or --allowed-addresses for the dedicated server). Anyone else is turned away before anything from their game is read, and their game tells them to ask the host to add them.

## Changes

- When you join by address you type the host's password once each time you start the game. It isn't saved anywhere.
- A blank or wrong password no longer gets tried again on its own, so a friend who left the password box open doesn't end up waiting.

Until everyone in your session has updated, join by address only with people you trust.
