# Sharing the stories of quest mods

Design of `bShareModQuests` (on by default, the host's choice). It shares the stories other plugins file under no quest
type, which the session leaves alone today: America Rising 2's 29 and Vault 88's 8. A quest filed under a shared type by
another plugin is shared too when it passes the same test (an objective, a journal or a conversation, runs once). So is a
repeatable job, the same but that it can run again: America Rising 2's four. Every other quest with an objective that is left
out has a line in the log saying why. How such a
story is told apart is in [QUEST-CLASSIFIER.md](QUEST-CLASSIFIER.md). What an author can say about their own quests is in
[COOP-RULES.md](COOP-RULES.md), and a short page for them is [QUEST-MOD-AUTHORS.md](QUEST-MOD-AUTHORS.md).

Every plugin's stories are judged and shared the same way, the Creations' included. There is no list of mods. Vault 88 and
America Rising 2 are only the ones tested first, and neither needs a rules file. The host can keep a quest out with a
`dont-share` line in the plugin's rules file ([COOP-RULES.md](COOP-RULES.md)), one line for each quest. A whole plugin is
left out by its name in the ini's `sQuestModsLeftOut`.

## What goes with a shared quest

What belongs to a quest of the plan counts as the game's own (`src/game/PlannedQuests.h`). A friend's line of it is heard in
its recording, a mod's own voices included. The enemies it makes are paired across the games. A friend's kill waits while our
game's run of the quest still needs that person to start, named by the quest or the last one left of a type in a place it names. A quest that isn't in the plan keeps none of this. Its lines come as
text, and its enemies are each game's own.

## Who decides

The host's game does, once, for everyone.

1. The host's game reads its quests and scripts, judges every stage of the stories it finds (a few seconds in the background, and
   the part that must run between two frames takes 2 ms of each),
   and lays the rules files over the result. That is the **plan**: which quests, and for each stage, scene and line that
   needs care, what kind it is.
2. The plan goes to the host's server, which checks it and sends it to every player before the quests' stages.
3. A friend's game doesn't judge anything. It checks the plan against its own files and follows it.

A dedicated server has no game to read. It asks the first player whose own `bShareModQuests` is on, whose game makes the plan
and sends it as a host's would, and checks it the same way. If that player leaves, the plan stays. If they leave before it is
whole, take more than three minutes, or have no such quest, the next one with the setting on is asked. One plan is taken for each
time the server asks. Once everybody has left, the next player who offers makes it anew.

These quests go with the story, so nothing of them is shared with `sStory` set to each player's own.

**The same files.** The plan carries a fingerprint of each quest: its type, flags, stages and objectives, how its aliases
are filled, and the script files bound to it and run by its stages. All of it is read from the plugins' own files, also what
another plugin changes in the quest, and never from the running game. So a quest that runs, or that a save or a script has
touched, is still the same quest. A friend's game works out its own. A quest that differs isn't shared with that
friend, in either direction, and neither is a quest with a stage that starts it or sets one of its stages, one step back and no
further. The rest of the mod stays shared. The friend is told which quests on screen, and the log says why for each. A
translated plugin matches as long as its scripts are the same. A friend without the mod shares none of it and is told so. The
rest of the session goes on as before.

**Different load orders are fine.** What is compared is the plugin's name and each quest's ID within that plugin, never the
full ID the game runs with, whose first digits are the plugin's place in one player's load order. Every ID in a message is
put into the receiver's own order. Which quests count as stories doesn't hang on the load order either, and a test judges
one mod as the second plugin and as a later one and expects the same list.

## Next to the quests we wrote rules for by hand

The base game, Far Harbor, Automatron and Nuka-World have hand rows, and a quest of another official add-on may be shared
without a plan too. The planner judges none of them, so each goes by the same code and the same rows with the setting on or
off, and tests hold that.

The one exception is a mod that changes such a quest and says so in its rules file. While that mod is loaded in the host's
game, each stage its file names goes by the file, laid over our row (`game/OverRows.h`), and every other stage goes by our
rows as before. What the rule doesn't speak of stays ours for that stage as well. A `not-hostile` leaves the row's move
alone, for one.

- Our rows keep some stages out of the friends' games because the player who does them pays, or because they move the main
  story on. A rule on such a stage needs a `share` on that very stage too, and the log says what it lifts.
- A developer's quickstart, a memory's way in or out, a stage that takes the controls until another gives them back, and a
  companion's own stage stay as they are. The log says which rule was left out and why.
- `share` on a whole quest does nothing if it is shared already. One that isn't, like a faction's repeatable jobs, has no
  shared stages to lay a rule over, and the log says that.
- `dont-share` or `own-choice` on a whole quest leaves it to each player: none of its stages is set in a friend's game, but for
  one the file has a `share` for. A quest that gives back the controls another quest takes, as the Institute part of the main
  story does, can't be left to each player, and neither can such a stage. The log says so.
- What a file lays over a quest goes with the plugin the file is for when that plugin is in `sQuestModsLeftOut`.

## Picks a quest makes as it starts

A quest fills its aliases as it starts, and some of them by a roll or by what is near: a dungeon to clear, one of four
towers. Two games then send their players to different places. So one game's picks are everyone's.

**Which picks count.** Read from the plugin's data by the host's game and put in the plan (`common/PluginPicks.h`). A pick counts
if it can differ between games, and one of these is true:

- it is a place
- an objective points at it
- it gets items as the quest starts, or has a script on it
- a script of the quest names it
- a condition of a line of dialogue asks for it
- another pick that counts is found from it
- the quest makes someone or something there as it starts, a captive at a marker or a part in a chest, and an objective points at that. Only a marker or chest found by a tag in a place, as the game can take that one from the place wherever the player is

It can differ if it is found by conditions, from the event that started the quest, from such a pick, or by a tag that more
than one reference in its place has. A guard's position or a patrol marker fits none of the seven, and stays each game's own.

**Who picks.** The game that starts the quest. It sends its picks, the server keeps the first set for each quest, and
everyone gets that set, those who join later too. The session's file keeps it, so one who joins after the server was restarted
gets those picks, whatever the quest holds by then.

**A quest the game won't start** is tried six times, 10 s apart, and then left alone. The next time a script here starts it, it
is tried again. Another game's picks for it, or a load, begin it anew as well.

**Two who start it at once make one start.** A script's start of such a quest is held in every game, the player's own play
included, until the server has said whose picks count, which takes as long as one message there and back. The first who asked
picks, and the others start theirs with those picks. Nothing can hold a quest the game starts by itself, from an event for one.
If two games did so at once with other picks, the first's count. The second player goes on alone with that quest and is told so.

**A friend's game starts the quest with those picks, or not at all.** When a friend's stage would start such a quest here, the
start waits for the picks. They are forced into the quest's own definitions for the start and put back after it. If one
can't be had here (something only the other game has, a place this game lacks), the quest isn't started. The log and a message
say which quest and why. It never starts with this game's own roll while the session shares it. One of the picks may be empty by
then, let go of by the quest in the game that started it. It stays empty where the quest can do without it, and is this game's
own where it can't: the game starts no quest whose required alias is empty (`FillAliases`, +66EE80).

**Nothing a script asked for is lost.** A script that starts such a quest sleeps for 15 seconds at most, and never in a save. After
that it goes on, and what it asked for, the quest and the stage, is remembered here and in the co-save. The quest is started
once its picks can be had, and the stage set. If the session ends first, or the quest turns out not to be shared here, it starts
with this game's own picks, as it would have alone.

**A pick that isn't loaded here** is taken from its place. Most references are only in memory near the player, but a place's own list
names all of its references of a kind, loaded or not. So where the quest finds the pick by a place, the game fills that alias from
that list, cut to the friend's one (`src/game/PlacePick.h`). It then reads the real reference by itself, wherever the player is, and
the quest's stages are set after that. Of several picks from one place, each goes to its own alias. The quest's aliases that stay each
game's own take none of them while the place has another. What the friend's game took is not judged again here: it may be dead or
disabled in this game. Only another quest's reservation counts.

**A pick that no place lists** (Vault 88's control boards, `DLC06MQ04`, which are found near the player) can't be taken from afar.
The start waits until the player is there, the player is told, and the log names the pick. Stages reached meanwhile are kept, and set
in order after the start.

**A start this game refuses** is asked again as a job's is: after 20 s, 1, 3, 10 and 30 minutes, 5 s after somebody joins, and at
once when a script here starts the quest. Unlike a job's it goes on every 30 minutes, since a story comes once. After the second refusal
the player is told that it couldn't start in their game yet and will be tried again. The log names what couldn't be filled.

**Quests that can run again.** Every run is its own, with its own picks and stages. It is told apart from others by the player and a
number, as the base game's repeatable jobs are (`RadiantSync`). A second run never gets the first one's stages. A run is shared
as soon as it runs. If a friend's stage would start the same job here too, that start waits a few seconds for the friend's run.
A run at the same place as the one before is a new run if its game saw it start. One found running after a load is taken for the
last one shared again for 15 minutes, so it isn't paid twice.

**A job whose player has left.** The games that share it send it to whoever joins later, so nobody misses it. A job turned down
because another run of it stands in a game is looked at again there once that one is over.

**A job a friend's game can't start.** The game can refuse a job, for example while another quest holds its place. The base game's
jobs and the mods' are treated alike (`RadiantWaits`), and the base game's with `bShareModQuests` off too. It is asked again after 20 seconds, 1, 3, 10 and 30 minutes, and whenever
somebody joins. It then starts with the stages the session has by that time. A job that has ended is never started. One that can
never work here, as its place isn't in this game, isn't asked again. While a job waits, the player is told once, after the second refusal, that it couldn't start in their game yet and
will be tried again. That it isn't shared with them is said only of one that never can be, and once more after the other. If their own run of the job was stopped for
the friend's and goes on because that one didn't start, they are told that their game runs it with other places or people. The log
names the places and people that couldn't be filled. A place's marker that this game hasn't loaded is no reason to refuse. The game
takes that very marker from the place's own list, as the friend's game did (`PlacePick`). In the base game's jobs a place's boss or map
marker is taken the same way, and if the friend's is held by another quest there, the game picks one itself as before.

A quest that could run again, but picks nothing and is started by no event, is no job. Its author left "runs once" off a story.
It is shared as a story is, so one who joins late gets its stages.

A story without "runs once" that does pick by chance can't be told from a job (a known limit). It is shared run by run, so one
who joins after its run ended doesn't get it. "Runs once" in the quest's record makes it a story.

**What can't be handed over.** An actor or an item a game makes as it runs is that game's own. A quest's enemy made so is
paired by its alias instead. A pick filled with one, when it counts, keeps the quest from being shared for that run, and the
log says so. An item each player gets for themselves isn't a pick.

## What each kind of stage does

| Kind | A friend who is there | A friend who is elsewhere | A friend who joins later |
|---|---|---|---|
| plain | set at once, as today's stages are | the same | set in order |
| moves the player | warned 3 s ahead, then set, once it moves the doer | warned 10 s ahead, then set. The stage's own script takes them there | set, with the move left out |
| takes the controls or the screen, no move | set at once. If nothing gives the controls back, they are after 90 s of play with nothing of the quest running and the player in no scene | set, with the taking left out | the same |
| turns a faction on the player | set at once | waits until none of that faction is near. Never skipped | the same |
| its script waits | the next stage of the quest waits until the script has ended, 60 s at most | the same | the same |
| damages a workbench's own pieces | marked done without its script, with its log entries and the objectives it always shows or completes. The host's game runs it, over the shared settlement's pieces | the same | the same |
| takes caps | set, with the payment left out: the one who did it pays | the same | the same |
| can't be read | set as a plain one, and logged with the reason | the same | set, with whatever moves the player or takes their controls or screen left out. They are told once for the whole catch-up, with the number of quests |

**Damages a workbench's own pieces** is read off the script: it takes the workbench's list of what was built there and damages
what is in it. Run in a friend's game, that would be the friend's own settlement. So a friend's own script can't set such a
stage either: the call is left out, and if a timer made it, the timer is started again, so a player who leaves the session or
loads its save alone still gets there. The stage waits until the host's own game reaches it, also while the link is down and
the friend's game joins again. On a dedicated server nobody's game hosts, and the stage is a plain one. The blast itself isn't
shown to a friend.

**A piece the player builds for a quest** (a desk, a machine) goes into an alias of the quest, by its script and in the game of
the one whose settlement it is. A friend's game has only a copy of the piece, and its alias stayed empty. The host's game now
tells which built piece each alias of the plan's plugins holds (`kAliasPiece` 304), and a friend's game puts its copy there
(`common/AliasPieces.h`, `src/game/AliasFills.h`):

- only once the copy stands, and only into an alias that is empty or whose reference is gone: what the friend's own save has
  there stays;
- never into an alias the game can't leave empty: the log names it;
- out again before the copy goes, when the host's alias lets go of the piece, when the session ends and before every save, and
  in again after the save. Should a save be made just as the quest starts or stops, when the engine takes no change, the save's
  record names the alias, and it is emptied after a load.

Two values that Vault 88's scripts set beside such an alias go with it (`src/game/AliasValues.h`): that the overseer's desk is
built, and that an experiment's machine is ready. A friend's game sets them while the alias holds its copy, and takes them back
with it and before every save. The machine counts as ready once the stage of its being built is done; that the host's loses its
power later isn't told. Any other value a script sets beside an alias is not carried over.

**Vault 88's workbench and build areas** aren't given by a stage: the press that puts a control board in makes the vault the
player's, or opens the area, and then sets the stage. So each game looks at its own save once a second, in a session that
shares the quest (`src/game/VaultRules.h`, `VaultShare.cpp`): with that stage done and the vault or the area not its
player's, it makes the call the press makes (`SetOwnedByPlayer`, the panel's `AddBuildArea`). One who joins late, and a save
from before this, are mended by the same look.

- The player keeps the vault and its areas in their own save. Nothing is ever taken away, and a vault they had and lost (an
  unhappy settlement, a raid) isn't given back.
- No control board is taken. One left over opens another area early, for everyone, or is scrap.
- An area opens once the player is in the vault; the workbench is theirs wherever they are.
- An area's call is made once until the next load, and not in the first 20 s played after one. It adds to the build budget and
  marks the area open only as it ends, and a call under way goes on from a save, so a second one would add the budget twice.
- Both own the vault then, so the host's game runs it, whoever put the board in.

A scene or a line can move the player too, with no stage. The doer's game sees its own script call and names the scene or
line that made it. It tells the others at once (they are warned), and again when the doer has landed (they are brought
there). Nobody is brought along by fast travel, the teleport key, a door, the console or another mod's script.

The game doesn't hold every quest's scenes and lines. It leaves out those of a quest that doesn't start with the game, reads
them when the quest starts and drops them when it stops (+2E9FA0, +673430, +673900). It looks that quest up by the ID
written in the file, not by the one the load order gives it, so whether a mod's scenes are there early depends on which
plugin loads second. The plan therefore never relies on having seen them:

- A move counts by the call itself. The scene or line is asked for its quest as its script runs, and it doesn't have to be in
  the plan's list. The list is for the log and for what a rules file says.
- A quest with no journal is a story if the player answers in its scenes. That is read from the plugin's file when the
  scenes aren't in memory (`common/PluginTalks.h`).
- A stage that starts a scene that isn't in memory is one that can't be read in full. So is a stage that may start another quest,
  if that quest's scenes aren't in memory and its plugin's file has one that begins as the quest starts, or it is one of the
  game's own quests.
- Which scenes are in memory also hangs on where the host stands: a quest with a location has them only while that place is
  loaded. So the same mission can have more unread stages in one session than in the next. It can't differ between two players of
  one session, because only the host's game judges, and the others follow its plan.
- The host's game reads the scenes a few at a time, a slice a frame, and the game may load and free them meanwhile, some of it on
  its loader's thread. Between two slices only IDs are kept (`src/game/ChildWalk.h`), and a quest's scenes are read only while
  the game can't touch them (`src/game/QuestChildren.h`).
- A rules file's line on such a scene holds if it names the scene by its ID. By its name it can't be found yet, and the log
  says so.

**A door moves the player only if it is a load door.** A script that has the player activate a door may send them through it or
only open a gate. The door's record tells (`common/PluginDoors.h`). What a script's door property holds is looked up in the
plugins' files, straight or through an alias and its location. If all of it is found, none of it has teleport data, and no
script on it does more than open, lock, animate or say something, the stage moves nobody. In every other case, and whenever
one of these can't be told, it counts as a move. `AR_MQ102` 120 (a door bar) and `ccBGSFO4115_DM_Quest` 100 (a gate) are
plain stages by this, and `AR_MQ206Enclave` 1500 and 2000 (the teleporter) stay moves.

**An item a stage takes from the player** is taken from each of them. A friend who doesn't have it loses nothing, and the
stage goes on. The game's `RemoveItem` ends at once for an item that is none or in somebody else's keeping, and takes
nothing if the player holds none (+115BF60, +114E930). `ccSBJFO4003_Quest` 60 is such a stage.

The controls a stage takes come back by something at the doer's side, an elevator that stops or a scene that ends. A friend
across the map may never see it, so they keep them.

"Left out" means the stage's script runs, but its calls that move the player, fade or tint the screen or take the controls are
dropped, as a caught-up stage's achievement already is. They are listed once, for the judging and for the hooks alike
(`common/PlayerCalls.h`). A call that gives something back is never left out: a fade in, `SetPlayerAIDriven(False)`, `EnablePlayerControls`, an
effect removed. `PopTo` and `ApplyCrossFade` take one effect off and put another on, so the first half is done all the same. It
holds for as long as the script runs, however long it waits, and over a save. The game says when a
stage's script has ended (its stage item events, +683860 and +682A80), so nothing is guessed from the script's own waits. A
stage can have several entries, each with its own conditions and script. Each is followed by itself, since the game tells only
the end of one whose conditions fail. The
stages it sets, of its own quest or another, the quests it starts and the scenes that begin with them are kept off the player with it. A script that keeps asking whether
something is loaded, which it never will be for someone who wasn't taken there, is told that it is from the fifth time on. A late joiner isn't dragged through every
old scene, and can go to their friends with the teleport key. If the game's script functions can't be watched (another
plugin took them), nothing is left out and the stage is warned of and set like a live one.

## When the move comes at a bad moment

A move is held, never lost, however long it waits. A stage its doer did just now stays one until it is set here, so a player
who sat for ten minutes is still warned and then taken along. The warning says what it waits for.

| The friend is | What happens |
|---|---|
| in a conversation | waits until it ends, for as long as its menu is open |
| in a scene of another quest | waits until it ends. One that stands still for 2 minutes of play, in the same phase and with nobody speaking, holds the move no more: they are warned as for any other move, and get back the controls its scripts took as the move is made, not before. A scene of the base game that takes their controls, or that they sit through, holds the move until it ends, and so does any scene while they ride in a vertibird |
| in a menu, the Pip-Boy, a terminal, or loading | waits. The countdown stands still while the game is paused |
| in a fight | goes. A mission's end takes them out of it |
| sitting, at a workbench, or getting in or out of power armor | asked to get up. After 30 s they go all the same, since a mission's own seat is left only by the move |
| in the air in a vertibird that another quest flies | waits until they are off it, however long the flight is. The mission's own flight, or a bird no quest can be named for, counts as a seat, as above |
| in power armor | goes in it |
| down | waits until they are helped up. If they load a save instead, they catch up like a friend who joins later, with the move left out, and the next live move takes them along |
| in a memory, or in the opening | waits until they are out |
| in Survival | goes. Survival forbids fast travel, and this is none |

If a new move comes while one waits, the last place wins. If the doer dies or leaves before landing, the others stay where
they are and are told. After landing, they are taken to the place itself, wherever the doer is by then.

### When the doer isn't moved yet

A stage's script can have more to do before its move: an item to look at, a message to answer, a talk. The doer's game then
says ahead of the stage that its script goes on, and the friends' games wait with it (`src/game/StageMoves.h`). They are
warned and taken along once the script moves the doer, or something it set off does (another stage, a scene, a quest).

The wait has no time limit. After three minutes the friend is told whom they wait for. It ends without a move when the
doer's script is over and nothing it set off has run for 10 s, or when the doer leaves, loses the link, loads a save, or
dies and comes back elsewhere. The stage is then set with the move, the fades and the control locks left out, so the quest
goes on and nobody is carried off alone. A friend who joins or loads a save during the wait waits like the others. Of two
such stages by one doer the second waits until the first is set, in one quest or two.

The word that ends a wait goes out behind the one that opened it, through the same queue (`src/game/LinkOutbox.h`), and is kept
and sent again with it when the link fails. A game that loses the link forgets what it waited for, and the server tells it anew
what is still open.

If the doer's game can't watch its scripts' calls, it says nothing, and the stage is warned of and set as it comes.

A stage done while the doer's own link is down opens no wait (a known limit). It is reported once the link is back and set as
it comes, so a friend can be moved ahead of the doer.

## Goals in any order

A quest often shows several goals at once, and two players do them in different orders. The five charges of `AR_MQ307` are
such goals. By number one of them is always lower than another, and a lower stage is otherwise taken as passed. So the plan
lists the goals of each quest, found in the mod's own scripts, and a friend's lower stage is set while its goal is still open
here. That holds live and for somebody who joins later, also when the joiner's own quest is further on. The game sets a stage
once, so a goal two players did counts once in every game.

A stage is a goal in one of three ways.

- **One of several of one count.** One stage shows their objectives together, each is closed by a stage of its own, and those
  stages call the same function or set the same stage. Or they all call one function that counts or asks after several stages
  or objectives, and sets the next stage. Or each asks after the others and they set the same stage. Two stages that close
  one objective are two ways it can end, and no such goals. With no objective a goal is open until the stage all of them
  lead to is done or the quest is past it.
- **Harmless late.** It closes an objective and shows none. Its script was read to the end, with the functions it calls and
  the stages of its quest it sets, and every call in it is known to do no harm late. It may ask, wait, say or play something,
  give the player something, or close an objective of its quest. Any other call rules it out, and so does a stage it sets
  that shows an objective, which would open again for whoever is past it. These are the game's own calls, so no mod is named.
- **Late by the quest's own order.** Whatever shows its objective is a higher stage, or sets a higher one in the same go,
  every time. Then the closing stage comes late in every game, the doer's too, and what its script does is what the quest
  means it to do. In `AR_RQ02` stage 100 shows an objective and 40 closes it. A stage can have several entries, each with a
  condition of its own, so each is judged by itself. `AR_SQ02` 420 shows an objective in one entry and sets 440 in another,
  and the two never both run, so 430 is an ordinary step there. A higher stage that is set only if something holds proves
  nothing either. A friend's goal counts while the objective is open and the quest is no further than the order has it. A
  stage that sets the one which shows the objective belongs to that order. `DLC06MQ03` 150 sets 145, which shows what 110
  closes, so 110 counts at 150.

  Such a goal comes after the higher stages of its order, whatever its number. While one of those still waits here, or its
  script runs, the goal waits too, for a minute of play at most. So a late joiner's quest does 100 and then 40 as the doer's
  did.

  One is refused all the same if it kills somebody, takes an item of the player's, or starts or ends a quest, itself or
  through a function or a stage it sets. A scene may start. One of a count is refused if it kills somebody or ends the quest
  each time it is done. What only the full count does belongs to the count. Where the scripts don't tell the two apart it
  counts, and the log names what it does.

A friend who loads an older save plays its lower stages again. Of those too only the open goals are set, where a quest of the
game's own takes any that was played after a higher one.

Every other lower stage is dropped, and the log of the host's game names the call that ruled it out. A stage that shows the
next objective is a step and no goal. One that takes an item is left out as well, since the player who is past it may need what
it takes. The log says which of the three ways applied to one it sets.

## Choices

One choice counts for the session, whoever makes it. In America Rising 2's first quest a player joins (70), refuses (80) or
attacks (85), and that is then so in every game. Two worlds in which the same people are friends and enemies can't stay in
step. A rules file can say `own-choice` for a stage where that is wrong.

## What can go wrong

- **A stage that can't be read moves or fights after all.** It happens where the friend stands, with no warning. The log
  names each such stage when the session starts, and a rules file can say what it is. Holding it back instead would stop the
  quest for the friend. In America Rising 2 that would be 24 stages, among them the trips by ship in `AR_MQ105`.
- **A choice kept in a script, not a stage.** The friend's game doesn't have it. In America Rising 2 a few values are
  written only by a scene or a line and read by a stage or a quest script: `AR_EnclavePlayerRank` (read by `AR_MQ105` 200,
  `AR_MQ204` 160 and the kick-out), and flags read by `AR_MQ301` 100, `AR_MQ305` 100 and `AR_MQ105` 87 and 88. The loadout
  picked in `AR_MQ205` is each player's own. `carries` is reserved for this and does nothing yet.
- **A lower stage after a higher one, that is no goal the plan could find.** The others take it as passed and it doesn't
  happen there (see "Goals in any order"). The log names each one with the reason. `AR_MQ206Enclave` 1500, `AR_MQ207` 2051
  and `AR_MQ306` 600 are set by the higher stage's own script, which runs in every game, so nothing is lost with those. For
  a mod where something is lost, `any-order` in a rules file has every lower stage of the quest set.
- **Two different choices in the same second.** Both reach both games. Nothing prevents that today either.
- **A move from a script's timer or a custom event** (a known limit). A timer a shared stage starts runs in every game and
  moves each player there. One that only the doer's game started brings nobody along, and the log says so. The same goes for
  an event one script sends another. What a stage sets off this way is no longer the stage's own script, so a late joiner
  isn't kept out of such a move, nor of controls it takes.
- **A script that waits for something only the others see.** Only a wait for something to load is ended for a late joiner.
  Any other goes on, kept off the player, and the quest's next stage is set after 60 s.
- **The setting turned off again.** Nothing of it is in the save but the quests' own progress. Each player goes on alone from
  where they are. A stage that was still waiting is not set.

## Protocol

New messages: the plan both ways, and a scene's move both ways. That needs a new minor version. Nothing is added to the
session's rules or its file. A host with the setting off sends no plan, and without one the server refuses these quests'
stages as it does today. Stages of such quests in the session's file stay in the file, and count again once a plan has their
quest, for those already here as well as for those who join later.

The session's file has the picks of these quests and the version of each quest its stages and picks are of, as the plan's
fingerprint, and what was set aside of other versions (layout 52, or 54 when the session also has dead quest aliases, written only when there are any).

**A mod updated between two plays of a session.** A stage's number may stand for something else in the new version. When the
plan is whole, the stages and picks of a quest whose fingerprint isn't the session's are set aside with the fingerprint they are
of, and count again once a plan has that version. So on a dedicated server one player with another version of a mod costs the
others nothing. Four versions of a quest are kept besides the one played now, and the one with the fewest stages goes first.
2048 are kept in all, with 16384 stages between them. What goes is named in the log. The stages of a mod's quest in a file that says no version are dropped. The players are told in one line how many
quests begin afresh. Their own games keep their progress, and the host's game tells its own anew.

The dead creatures of quests are the exception (the list in `src/game/QuestAliasDeaths.h`). Each is listed under its quest and
alias, and the alias may be someone else's in the new version. So once a quest of the plan has changed, the dead of all of that
plugin's quests are dropped from the list, not set aside, and the log says how many. They stay forgotten if the old version
comes back. At worst a creature stands alive again for someone who joins later, which is better than killing the wrong one.
The change is only known once the plan is whole, so a game that is here before that still hears the old list first. A plugin with
no quest in the plan has no known version, and its dead stay on the list. So do those of a file that says no version.

The numbers 217 to 220 belong to the built machines, so these are 221 to 228.
