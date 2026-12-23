# Co-op rules files, version 1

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
EX_Main02     600      hostile          faction=Fallout4.esm:0x01CBED   # a base game faction
EX_Main03     61       takes            what=screen
EX_Main03     61       takes            what=controls                   # both, on one stage
EX_Main03     70       gives-back       what=screen
EX_Main03     70       gives-back       what=controls
EX_Main04     scene:0x00539F   everyone-moves    # the talk that flies the player out
EX_Main04     line:0x00535B    no-move           # only looks like a move
EX_Side01     *        dont-share       # a radio signal
0x0012AB      10       everyone-moves   # a quest with no editor id
EX_Main04     40       new-word         else=dont-share

# a quest of a plugin this one has as a master
"Other Mod.esm:OM_Main02"   30   not-hostile
```

## The file

- Plain text, UTF-8, any line ending. One statement on a line. Words are parted by spaces or tabs.
- `#` starts a comment that runs to the end of the line. After a rule, the comment is its reason and goes in the log.
- Anything with a space in it goes in double quotes, the whole word: `"Other Mod.esm:OM_Main02"`,
  `faction="Other Mod.esm:0x000800"`. A `#` inside quotes is no comment.
- Upper and lower case count as the same everywhere.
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
| quest | which quest (below) |
| stage | which part of the quest (below): a stage, a range of stages, a scene, a line of dialogue, or `*` for all of it |
| rule | one word (below) |
| key=value | options of that word |

### Naming a quest

| Written | Means |
|---|---|
| `EX_Main01` | the quest with that editor id, made by the file's own plugin |
| `0x0012AB` | the quest with that id within the file's own plugin |
| `Other.esm:OM_Main02`, `Other.esm:0x04B2D9` | a quest made by another plugin, which the file's own plugin must have as a master |

A quest belongs to the plugin that **made** its id, even if a later plugin changes it.

**An id within a plugin** is `0x` and up to six hex digits: the record's id without the two digits of the plugin's place
in the load order. For a light plugin (`.esl`, or one flagged so) it is the last three digits, at most `0xFFF`, without
the `FE` and the three digits of its place. `0x0012AB` can therefore never be a light plugin's, and a reader logs it as a
quest that isn't there.

### Naming a part of the quest

| Written | Means |
|---|---|
| `40` | that stage |
| `10-40` | those stages, both ends included |
| `scene:0x00539F` | that scene of the quest, and every line said in it |
| `line:0x00535B` | that line of dialogue of the quest (its topic info) |
| `*` | the whole quest: all its stages, scenes and lines |

Not every effect belongs to a stage. A scene or a line of dialogue can move the player by its own script, without setting
one. `scene:` and `line:` name those. The id is within the plugin that made the quest. If another plugin made the scene or
line, that plugin goes first: `scene:Other.esm:0x00539F`. A scene may also be named by its editor id.

For a scene or a line, the moving words mean its own move:

- `everyone-moves` and `near-moves` bring the others to where the doer ends up.
- `only-doer` moves the doer and nobody else. Nothing is marked done, since there is no stage.
- `no-move` says it doesn't move the player at all.

A stage that a scene or line sets is still judged as that stage. Words that make no sense for a scene or a line (`share`,
`any-order`, `host-picks`) are logged and ignored there.

### Naming a record in an option

A faction, a global or a quest in an option may come from any loaded plugin, a master or not:

- `Fallout4.esm:0x01CBED`: the plugin that made it and the id within it. This always works.
- `EX_RaiderFaction`: its editor id. The file's own plugin is looked at first, then all the others. If two others use the
  same one, or none has it, the line is logged and ignored. Many games drop most records' editor ids once loaded, so a
  reader may be unable to find one it could name in an editor. The log then asks for the first way.

## Rule words

These mean the same in every game. "The doer" is the player whose game set the stage. "The others" are everyone else in
the session.

| Word | Group | What it does | Options |
|---|---|---|---|
| `share` | sharing | set at the others' too. With `*`, the quest counts as a story though it wasn't recognised as one | |
| `dont-share` | sharing | stays in the doer's game | |
| `own-choice` | sharing | each player chooses: never set from another player's game, and never filled in for one who joins later | |
| `everyone-moves` | moving | moves the player. The others are warned, then moved too, wherever they are | `warn=<seconds>` |
| `near-moves` | moving | the same, but only for players near the doer | `within=<units>`, `warn=<seconds>`, `far=hold` or `far=mark` |
| `only-doer` | moving | moves or changes the doer alone. At the others' it is marked done and its script is not run | |
| `no-move` | moving | was taken for a stage that moves the player, and isn't one | |
| `hostile` | fighting | turns a faction on the player. At the others' it waits until none of that faction is near | `faction=<record>`, `when=<quest>:<stage>` |
| `not-hostile` | fighting | was taken for a stage that turns a faction on the player, and isn't one | |
| `takes` | controls | takes something from the player without moving them | `what=screen`, `controls` or `saving` |
| `gives-back` | controls | the stage that gives it back. It is never held or skipped once `takes` has run | `what=` as above |
| `reward-everyone` | rewards | every player gets what the stage gives | |
| `reward-doer` | rewards | only the doer gets it | |
| `quest-item` | items | gives or takes the one item an alias holds, so there is one in the session | `alias=<name>` |
| `changes-character` | character | changes the player themselves: a faction joined, a perk, a spell | `who=doer` or `everyone` |
| `host-picks` | none | the host's game picks the people and places, and the others start with the same ones | |
| `carries` | none | a choice is kept in a script property or a global that one game's dialogue writes. It goes along with the stage | `property=<name>`, `script=<name>`, or `global=<record>` |
| `any-order` | none | the quest sets a lower stage after a higher one on purpose, so a lower number isn't old news | |

`warn` is 10 seconds unless given. `within` is 4096 units unless given.

`when=` makes a `hostile` rule count only if that other stage is done in the doer's game. The part after the last colon
is the stage.

`carries` needs `property=` or `global=`. `script=` names the script on the quest that has the property, and is needed only
if more than one has it. Only numbers, true or false, and text are carried. With `*` the value goes to the others whenever
it changes, since a line of dialogue may write it without setting a stage.

A mod need not support every word. One it knows but doesn't support is **reserved**: read, logged as not supported yet,
and ignored (or replaced by `else=`). Each mod says which it supports.

### Before you write `only-doer` or `near-moves`

Both can lose part of the story for a player. Where a stage is marked done without its script, that player's game runs
nothing of it: objectives shown or closed, doors opened, people enabled, the next quest started.

- `only-doer` does this to all the others. Use it only when the stage does nothing but move or change one player, such as
  sitting in a chair.
- `near-moves` does it to a player who is far away. `far=hold`, the default, holds the stage for a set time in case they
  come near, then marks it done, and later stages go on. `far=mark` marks it done at once.

**For a story's main line, use `everyone-moves`.** It is the safe word. If a stage does more than move one player and still
shouldn't move everyone, split it in your mod.

### Which rule counts

A stage, scene or line can have one rule from each group. Within a group a single stage beats a range, a range beats `*`,
and a shorter range beats a longer one. A line beats its scene, and a scene beats `*`. Between equals the later line wins.

- In the controls, items and `carries` rows, a different `what=`, `alias=`, `property=` (with its `script=`) or `global=` is a
  different rule. One stage can take both the screen and the controls, or carry two properties.
- Words with no group stand beside everything else and each other.

**A rule never turns a guard off in silence.** `share` on a stage that moves the player still warns and moves them, and on
one that turns a faction on them still waits. Only `no-move`, `not-hostile` and `only-doer` take a guard away, and each is
logged with the file it came from. If the rule is for another plugin's quest, both plugins are named.

### A quest that hasn't started

Setting any stage of a quest that isn't running makes the game run its start-up stage first. A reader therefore judges
that stage's rules as well, and the stricter of the two counts.

### Words for one game only

They start with the game's word and a colon, such as `skyrimse:crime` for a crime and its bounty. A reader for another game
skips them without a warning. Version 1 defines none, and keeps `skyrimse:crime` for that use. A word that turns out to be
useful in both games is added again without the prefix.

## Newer files and mistakes

A new kind of exception is a new word, not a new file format. Old readers must live with newer files, so:

- **Unknown word, unknown option or a line that can't be read.** That line is logged and ignored. The others still count.
- **`else=<word>`.** Any rule may carry it. A reader that doesn't know or support the rule's word uses this one instead,
  without options. Use it when plain ignoring would be wrong.
- **A higher version.** Logged once, then read line by line by the same rules. The version goes up only if the meaning of
  something that already exists changes, and a new word is not such a change.
- **A quest that isn't there, a plugin that isn't a master, or a stage, scene or line the quest doesn't have.** Logged and ignored.
- Nothing in a file can stop the game or the session. The worst a bad file can do is have no effect.

## Limits

The file comes from someone else, so a reader trusts none of it.

| What | Most |
|---|---|
| File | 256 KB |
| Line | 512 bytes |
| Rules in a file | 4,000 |
| Rules in the session, all files together | 8,000 |
| Editor id, word, value | 128 characters |
| Options on one line | 8 |
| Stage | 0 to 65535 |
| `warn` | 0 to 30 seconds |
| `within` | 1 to 100000 units |
| Mistakes logged from one file | 20, then a count |

A file over the size or rule limit is refused as a whole, since half a set of exceptions can be worse than none. The same
goes for the session: past its limit whole files are left out, the later plugins in the load order first, and the host is
told which. A longer line is only that line's mistake.

Editor ids, words, property and script names take letters, digits, `_`, `-` and `:`. A plugin's file name may also hold
spaces and most signs, but no slash, colon, `|`, quote or `..`. Control characters never reach the log.

## Where it goes

| Whose | Where |
|---|---|
| The mod author's | `Data\CoopRules\<plugin file name>.txt`, a loose file |
| The co-op mod's own | the co-op mod's own folder, same file name |

Only files of plugins in the load order are read, by name. The folder is not searched.

**A plugin's own file replaces the co-op mod's file for that plugin as a whole**, if it can be read. The two are never
mixed, so an author sees exactly what counts. The co-op mod logs each of its own rules the author's file leaves out, by quest
and stage, and how many there are. A short file from an author could otherwise drop earlier fixes unseen.

**Rules for another plugin's quests are laid over that plugin's rules, line by line.** They come after it, so between equals
they win, and of two such plugins the later in the load order wins. A small plugin made only for its rules file can patch
another mod this way.

**The game's own quests.** A co-op mod has rules of its own for the quests of the game and its add-ons. A file may name a
stage of one if its plugin changes that quest, and the rule is laid over the co-op mod's own the same way. The stages it
doesn't name stay as they are. Where the co-op mod keeps a stage from the others because it takes payment or moves the main
story on, the file also needs `share` on that very stage, and the log says so. A stage that would break the quest in another
player's game, such as a way into a memory, stays the co-op mod's, and the log says why.

**One rule set for the session, the host's.** It goes to the others when they join, and they use it in place of their own.
Only rules that count for plugins in the load order are sent. It is checked on arrival like any packet from outside, by the
same limits.

## For whoever reads the format

The parser takes text and gives back rules and mistakes. It knows no game, no file system and no network. It gets the game's
word, the plugin's name and the words the mod supports. Looking up editor ids, masters and stages comes after it.
