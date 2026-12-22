# Co-op rules files, version 1 (draft)

A small text file that tells a co-op mod where one plugin's quests are an exception. The same format serves every
co-op mod that reads it, whatever the game. It holds **exceptions only**. A co-op mod works out the rest from the game's
own data, and a plugin with no file still works.

A file is data. It can't run anything, and it needs no code and no dependency from the mod that ships it.

## Example

```
coop-rules 1
game fallout4
plugin ExampleMod.esp

# quest       stage    rule             options and reason
EX_Main01     *        share            # a story the co-op mod doesn't recognise
EX_Main01     200      everyone-moves   # the way out of the vault
EX_Main01     300-320  only-doer        # the player who sat in the chair
EX_Main02     70-85    own-choice
EX_Main02     500      hostile          faction=EX_RaiderFaction
EX_Side01     *        dont-share       # a radio signal
0x0012AB      10       everyone-moves   # a quest with no editor id
EX_Main03     40       new-word         else=dont-share
```

## The file

- Plain text, UTF-8, any line ending. One statement on a line. Words are parted by spaces or tabs.
- `#` starts a comment that runs to the end of the line. After a rule, the comment is its reason and goes in the log.
- Three lines come first, in this order. A file without them is refused as a whole.

| Line | Meaning |
|---|---|
| `coop-rules 1` | the format and its version, a whole number |
| `game <word>` | which game: `fallout4`, `skyrimse`. A file for another game is refused |
| `plugin <file name>` | the plugin the file is for, extension included. It must match the file's own name |

Every other line is one rule:

```
<quest> <stage> <rule> [key=value ...] [# reason]
```

| Part | Meaning |
|---|---|
| quest | the quest's editor id, or its id within the plugin as `0x001234` (some quests have no editor id). Either way the quest must come from the plugin the file is for |
| stage | a number, a range `10-40` with both ends in it, or `*` for the whole quest |
| rule | one word, below |
| key=value | options of that word. A value has no spaces |

Upper and lower case count as the same everywhere.

## Rule words

These mean the same in every game. "The doer" is the player whose game set the stage. "The others" are everyone else in
the session.

| Word | Group | What it does | Options |
|---|---|---|---|
| `share` | sharing | set at the others' too. With `*`, the quest counts as a story though it wasn't recognised as one | |
| `dont-share` | sharing | stays in the doer's game | |
| `own-choice` | sharing | each player chooses: never set from another player's game, and never filled in for one who joins later | |
| `everyone-moves` | moving | moves the player. The others are warned, then moved too, wherever they are | `warn=<seconds>` |
| `near-moves` | moving | the same, but only for players near the doer | `within=<units>`, `warn=<seconds>` |
| `only-doer` | moving | moves or changes the doer alone. At the others' it is marked done and its script is not run | |
| `no-move` | moving | was taken for a stage that moves the player, and isn't one | |
| `hostile` | fighting | turns a faction on the player. At the others' it waits until none of that faction is near | `faction=<editor id>`, `when=<quest>:<stage>` |
| `not-hostile` | fighting | was taken for a stage that turns a faction on the player, and isn't one | |
| `takes` | controls | takes something from the player without moving them | `what=screen`, `controls` or `saving` |
| `gives-back` | controls | the stage that gives it back. It is never held or skipped once `takes` has run | `what=` as above |
| `reward-everyone` | rewards | every player gets what the stage gives | |
| `reward-doer` | rewards | only the doer gets it | |
| `quest-item` | rewards | gives or takes the one item an alias holds, so there is one in the session | `alias=<name>` |
| `changes-character` | character | changes the player themselves: a faction joined, a perk, a spell | `who=doer` or `everyone` |
| `host-picks` | setup | the host's game picks the people and places, and the others start with the same ones | |
| `carries` | setup | a choice is kept in a script property or a global that one game's dialogue writes. It goes along with the stage | `property=<name>` or `global=<editor id>` |
| `any-order` | setup | the quest sets a lower stage after a higher one on purpose, so a lower number isn't old news | |

A mod need not support every word. One it knows but doesn't support is **reserved**: read, logged as not supported yet,
and ignored (or replaced by `else=`). Each mod says which it supports.

**A rule never turns a guard off in silence.** `share` on a stage that moves the player still warns and moves them, and on
one that turns a faction on them still waits. Only `no-move`, `not-hostile` and `only-doer` take a guard away, and each is
logged with the file it came from.

**Which rule counts.** A stage can have one rule from each group. Within a group a single stage beats a range, a
range beats `*`, a shorter range beats a longer one, and between equals the later line wins.

### Words for one game only

They start with the game's word and a colon, such as `skyrimse:crime` for a crime and its bounty. A reader for another game
skips them without a warning. Version 1 defines none, and keeps `skyrimse:crime` for that use. A word that turns out to be useful in both games is added again without the prefix.

## Newer files and mistakes

A new kind of exception is a new word, not a new file format. Old readers must live with newer files, so:

- **Unknown word, unknown option or a line that can't be read.** That line is logged and ignored. The others still count.
- **`else=<word>`.** Any rule may carry it. A reader that doesn't know the rule's word uses this one instead, without
  options. Use it when plain ignoring would be wrong.
- **A higher version.** Logged once, then read line by line by the same rules. The version goes up only if the meaning of
  something that already exists changes, and a new word is not such a change.
- **A quest that isn't in the plugin, or a stage the quest doesn't have.** Logged and ignored.
- Nothing in a file can stop the game or the session. The worst a bad file can do is have no effect.

## Limits

The file comes from someone else, so a reader trusts none of it.

| What | Most |
|---|---|
| File | 256 KB |
| Line | 512 bytes |
| Rules | 4,000 |
| Editor id, word, value | 128 characters |
| Options on one line | 8 |
| Stage | 0 to 65535 |
| `warn` | 0 to 30 seconds |
| Mistakes logged from one file | 20, then a count |

A file over the size or rule limit is refused as a whole, since half a set of exceptions can be worse than none. A
longer line is only that line's mistake. Editor ids, words and values take letters, digits, `_`, `-`, `.` and `:`. A
plugin's file name may hold spaces, but no slash, no colon and no `..`. Control characters never reach the log.

## Where it goes

| Whose | Where | Which counts |
|---|---|---|
| The mod author's | `Data\CoopRules\<plugin file name>.txt`, a loose file | this one, if it can be read |
| The co-op mod's own | the co-op mod's own folder, same file name | only when the author's is missing or refused |

One file replaces the other as a whole. The two are never mixed, so an author sees exactly what counts. Only files of
plugins in the load order are read, by name. The folder is not searched.

**One rule set for the session, the host's.** It goes to the others when they join, and they use it in place of their own.
It is checked there like any packet from outside, by the same limits. A co-op mod that can't send it yet compares the
rules instead (what they mean, not the bytes, so a changed comment is no difference) and warns the player clearly.

## For whoever reads the format

The parser takes text and gives back rules and mistakes. It knows no game, no file system and no network. It gets the game's
word and the plugin's name to check the first three lines. Looking up editor ids and stages comes after it.
