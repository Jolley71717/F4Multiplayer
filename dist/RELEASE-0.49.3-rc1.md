## 0.49.3-rc1

This is a test build. If something breaks, please report it on GitHub.

Works with 0.49.0 to 0.49.2 in the same session. To get every fix, everyone should update, and a dedicated server too.

## New

- **You can crawl when you go down.** This is on by default now. The host can turn it off in the F1 menu (Crawl while down), and it stays off. On a dedicated server, `--no-downed-crawl` turns it off.

## Fixes

- **E uses what is behind a friend.** When a friend stands in front of a container, a door, a workbench or something you can pick up, the prompt and E go to that, not to the window for giving your friend something. With none of those behind them you can give them something as before.
- **A short network drop no longer loses things on their way to friends.** What could not be sent waits and goes out in order when the connection is back.
- **A friend's switch shows on or off as it really is.** At a settlement another player owns, every switch used to look switched on.
- A wire that a friend strings and that comes up invisible in the host's game is drawn again.
- When an enemy you can't see hits you, the mod's log now says why it couldn't be seen. Please add the log to your bug report.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
