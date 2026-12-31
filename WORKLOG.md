# Work log

What was changed and decided in this project, newest first. 0.45.0 is public on GitHub; nothing is on Nexus.

## 2026-12-31

### Decisions
- **Loot: everyone gets their own full copy** (Cole, after the first real session). A friend emptying a box or a body leaves yours full.
- **One-time finds: everyone gets theirs**, with a word on screen (Cole). Bobbleheads, perk magazines, the "You're SPECIAL!" book.
- **One talk per NPC**: whoever's game runs the NPC has the talk, friends watch and vote.
- **Bug reports from the pause menu**, sent to Cole's private Discord forum. The link is in no public file.
- A find made while a friend was disconnected is not given to them later. A save made before 0.46.0 has no list of finds: an item
  found and sold in it can come once more.

### Changes
- Steps drawn at a friend's real speed (the "ice"), looting and reaching drawn, crouching and jumping told at once.
- Each place of a couch is told, so a friend sits where they really sit, and is seen sitting down and getting up (Astra's work,
  put right in the game: the file's arrival can't be read, and the sit prompt and a talk don't stop it).
- The hotkeys are read on a thread of their own, Havok checks and the Pip-Boy's door reads spread over frames.
- After Astra's review: a new game's character gets nothing the last one's friends found, a lost answer about an NPC no longer
  leaves two talks open, a full list of finds gives nothing, and F1 closing our menu can't open it again.

### Findings
- **Part of the fps drops was ours:** asking Windows for 27 keys a frame took 1 ms of every frame, up to 5. The mod's work a
  frame fell from about 1.4 ms to 0.33-0.39 ms (two copies standing in Sanctuary, another game running). Not measured in a fight.
- **Measured on 04f8e945 in two copies of the game** (one PC, loopback): a running friend's planted foot drags 0.21-0.26 of their speed,
  the player's own 0.20-0.28 (1.0 is a glide); sitting down and getting up plays through at both seats tried; standing and running about, the
  mod took 0.4-0.5 ms of a frame at the median, 1.5-2.0 at p99, 5.4 at worst; a friend is where they are on both maps;
  a friend's pistol shot at Codsworth during the host's talk with him was refused and the talk went on.
- **After Astra's work on quest checks and NPC refreshes**, the same standing and running course: 0.3-0.4 ms at the median, 0.8-1.4 at
  p99, 1.7 at worst. One long frame in each game while running had none of our work in it. Not measured in a fight.

## 2026-12-30

### Decisions
- **Build on F4Multiplayer v0.44.0** (GPL-3.0) instead of starting over. Cole's choice.
- **Our version gets its own name.** Working title: *Sole Survivors*. "F4Multiplayer" is the original author's mod on Nexus.
  Credit to them stays visible.
- **No VM.** Testing uses one PC with a scripted friend, then a real friend.
- **No change to the movement code.** See the finding below.
- **Astra** (`gpt-6.3-astra`, high effort) works on the name, bug report screen and keeping our sessions apart from the
  original mod's. Claude Opus 5.6 does the in-game testing and reviews Astra's work before it is merged.

### Changes
- `CLAUDE.md`, `AGENTS.md`: this project's rules replace upstream's (no publishing, pushing or posting unless Cole asks).
- `tools/fastlane/record.ps1`: records the player walking a course, for a scripted friend to repeat.
- On the PC: Visual Studio 2022 Build Tools, xmake and WinDbg installed. In the game folder: F4SE 0.7.9, Address Library, our build.
  `bDevChannel = true` is on for testing and must be off for real play.

### Findings
- **Rubberbanding at the Vault 111 platform edge: the test script's fault.** It walked a blind circle through the valve and rim.
  With the player's real steps recorded and replayed, a friend crossing the same edge had 0 backward steps (603 drawn frames
  running, 842 walking). One PC and a local connection; not yet tested over the internet or with a real second player.
- **Game freeze at 02:39:51: not the mod.** A USB audio device changed state and Windows' XAudio 2.7, which the game uses,
  deadlocked: thread 75 (`OnSessionDisconnected`) held its lock and waited for thread 35 (`CGraphManager::ThreadProc`), which
  waited for the same lock. The game's audio thread, a job thread and the main thread then queued up behind them.
- **To look into:** at a slow walk with run toggled on, the friend's walk/run choice flickered 9 times in 14 s of a looped
  replay. It may come from the replay's restarts.

### Sole Survivors identity and bug reports (Astra's branch merged, then finished here)
- Name, credit, session isolation, bug report page and next-launch notice. Technical file names stay F4Multiplayer.
- New SOLE SURVIVORS wordmark, drawn from our own points (no font, so no font licence). The name beside the version is gone: the logo
  says it.
- The after-crash notice says which menu entry to open instead of naming a file. The report texts are translated into 12 languages by
  Claude; a native speaker should check them before release.
- HUD notices still start "Multiplayer:". It says what the line is about, so it stays.
- Tested in the game (one PC): smoke lane 7/7; report written, folder and form buttons; `crashtest` and a main thread suspended for
  16 s each left a report, and the next launch showed the notice. An F4Multiplayer 0.44.0 bot was refused with the reason.
- Not tested: friends' logs in a report, Steam joins, two real games, the translated menus on screen.

### More findings
- **Walk/run flicker explained.** With run toggled on and a gentle stick, a friend's first 0.2 s of walking shows as a run
  (`Gait::WalkPace`, `WALK_HOLD`). Upstream chose that so a real run starts as a run. Left as it is.
- **The audio freeze** is in Microsoft's XAudio 2.7, which the game loads. Worked around since: see below.

### Co-op conversations
- While one player talks to an NPC, friends within about 20 m see the same four answers and suggest one with the arrow keys or a
  controller's D-pad. The talker sees who suggests what and still decides. Texts translated into 12 languages by Claude (not checked by native speakers).
- Decided: no vote that forces an answer. The one talking always picks.
- The D-pad normally opens favorites; it does so again as soon as no friend nearby has answers up. With any menu of your own open,
  the arrow keys and D-pad stay with that menu (the first version suggested an answer from inside containers, workbenches and more).
- Tested in the game (one PC, bots as friends, a made-up controller): `talk-together` 16/16 and `talk-codsworth` 5/5 (the second with
  Codsworth's real conversation outside Vault 111, run before the controller was added). Not tested: two real games, a real controller, other mods' dialogue menus.
- Limits: a mod that replaces the dialogue menu may stop friends seeing the answers.

### Test package for two real games
- `tools/package.ps1` makes `dist/out/F4Multiplayer-0.44.0.zip` (not uploaded). Installed from the zip, the build passed the smoke lane
  7/7 on one PC. The privacy scan now allows two exact phrases that hold Cole's user name by chance.
- `bDevChannel` is off again in Cole's game.

### Two real games on one PC
- Two test copies of the game (`E:\SoleSurvivors-test`, archives hard-linked) run side by side, each with its own Documents and settings.
  They must start at the same moment: the game refuses to start while another copy's window exists. Joined by address, not Steam.
- Worked, both ways: joining with the host's OK, leaving and rejoining, movement (drawn about 0.1 s late, mean error 3 units, no jumps),
  containers, a pickup, a dropped item, enemies and their damage, a shared kill, 6 downs and 6 revives, teleporting to a friend, matching
  loot on 7 of 7 placed raiders, the main quest's stage, and the Codsworth conversation with the D-pad suggestion. No crash, no logged error.
- **The audio freeze is not rare.** A Windows audio device change at 07:06:50 froze both games at once, in the same XAudio 2.7 lock as
  02:39:51. The rest was tested with the game's sound off.
- The game's own tutorial message boxes still stop a player mid-fight in a session (`bHideTutorials` hides only the hints).
- Not tested: Steam invites and voice, sound, a real internet connection, a real controller, long sessions, interiors, workshop building.

### The game keeps its sound when an audio device goes
- **Fixed.** Windows' XAudio 2.7 dies or locks up when its sound device goes away (a headset unplugged, a USB device resetting,
  a monitor with speakers sleeping). It now never hears of it: our stand-in device sits between XAudio and Windows, keeps the
  sound's clock running and moves it to the device Windows uses now. `bSteadySound` (on) turns it off.
- A friend's voice comes back the same way: its output is opened again if it stays stuck for 2 s.
- Measured without the game (a small program on the same XAudio, a virtual sound device switched off and on): as Windows ships it, 5 of
  8 runs crashed and 3 went silent for good. With the fix 18 of 18 kept playing, after a gap of about 45 ms.
- In two real games: the device taken away 10 times from each, 20 of 20 played on within 48 to 60 ms. With the fix off in one copy, that
  copy had no sound from then on. Following 6 changes of device, the sound was measured on the new one each time.
- Not tested: a real headset pulled out, a PC with no sound device left (unit test only), the voice part in the game.

### Tutorial boxes no longer stop a player in a session
- The ten boxes that can come up in a fight (low health, a crippled limb, being hunted) are corner notices in a session. Others, which
  come up while looking at something new, stay boxes. Alone, all are as the game made them. Follows `bHideTutorials`.
- Seen in both real games: "Your leg has been crippled" as a notice, no box. The low health one was not seen, only its setting.

### Escaping Vault 111 together
- **Two new characters can now play from the cryo pod on together.** The host can open the session as soon as they step out of the pod
  (it was refused until they left the vault). With two or more in the vault: the same radroaches, doors, containers, damage and kill XP,
  and reviving works.
- Decided: the part before the bombs and the waking scenes stay each player's own; they lock one player's camera and controls. So do
  the Pip-Boy, the doors a scene opens and the lift.
- Decided: what lies about in the vault (the pistol, ammo, stimpaks) is there for each player. The first try shared it, and the second
  player had no weapon.
- Decided: a new character alone in the vault keeps it to themselves, so somebody who joins later doesn't find it emptied.
- **Fixed on the way (it was in the original mod):** the scene where the spouse is taken plays in a cell the mod didn't know, so a host's game
  began hosting in the middle of it.
- Found: a character gets its ID at New Game, not when it is named. (That a new name at the vault's exit can't end a session was wrong: see
  "Walking Vault 111 together".)
- `newgame` on the dev channel starts a New Game from the main menu.
- Tested in two real games: New Game in both, jumped by console to the vault, then the real pod, murder and waking scenes; hosting began
  as the host stepped out, the friend joined there; pickups for each; an autosave loaded by the friend and by the host kept both in the
  session. From a start set up by console: a roach hunting both, a kill credited to a friend, a door both ways, a down and a revive, and
  leaving one after the other. No logged error.
- Not tested: walking the whole vault by hand (the Pip-Boy, the big door and the lift scene with a friend there), more than two players,
  Steam.
- Known limit: a save made with the console's `save name` has no character ID in its name, so loading it counts as another character and leaves
  the session. The game's own saves are fine.

### Unit tests side by side
- All 7,022 pass. `tools/tests.sh 10` runs them in about 4 minutes instead of 19. The new order showed a crash one long run never had: a sound test
  ended before the sound's own thread had started. The test waits for it now. The mod was not at fault: in the game that thread outlives
  nothing it uses.
- A test read two bytes past a text (`AutoSaveRulesTests.cpp`, from the original mod); fixed. Found with MSVC's address checker.

### Play together: a party in the main menu
- **Friends now gather at the main menu and load in at the same moment.** *Multiplayer*, *Play together* opens a party; friends come by
  Steam's *Invite to Game* or *Join Game*, or by address. Each picks a character or a new one, the host presses *Start for everyone*, and the
  session opens by itself. Nobody has to press Host or is asked twice.
- Decided: **no spectating and no other beginning.** The opening locks one player's camera and controls, so a second player could only watch.
  Everyone plays it in their own game at the same time, sees how far the others are, and meets as the pods open.
- Decided: the host can instead start new characters **in Vault 111**: face at the mirror, the game's own name and SPECIAL form, then the pod.
- Decided: a party doesn't switch `bHost` on. Starting one tonight doesn't make tomorrow's game host.
- Decided: a guest who goes back to the main menu stays in a session they were in, as anyone else who joined does.
- The session's server can't open before the host is in the world, so the party has a small link of its own that closes as the server opens.
- Tested in two real games, joined by address:
  - Two saved characters: both in one session 6 s after *Start for everyone*.
  - Two new ones *in Vault 111*: mirror, form, pod and waking in both; the friend was in 4 s after the host stepped out, and the vault was shared.
  - Leaving, being removed, being turned away, the host closing the party, a friend who hadn't picked when the host started, coming to a host
    who plays already, and the host back at the main menu.
- 26 new unit tests.
- Not tested: **Steam's side of it** (invites, *Join Game*; one Steam account here), typing a name in the form, *Before the bombs* played
  through, more than two players.
- Known limits: an invite accepted while the game is closed starts Steam's own launcher, not F4SE. On game versions other than 1.11.240 a new
  character needs New pressed by hand; the party goes on.
- The 53 new texts are translated into 12 languages by Claude; a native speaker should check them before release.

### Travelling together, and gun bashes
- **When a friend beside you fast travels, you're offered to go along** (hold F7). You arrive once they have. Holding F7 while a friend is behind any
  loading screen now waits for them; before, it took you to the place they had just left.
- **Friends see you bash with a gun.** Only players' bashes, not those of NPCs a friend's game runs.
- Tested in two real games: bashes seen on the friend's figure; Vault 111 to Red Rocket followed, with the offer up as the loading screen came.
- Not seen: the offer's line on screen (the log has it; the second player's idle camera hid their HUD each time).

### Limbs blown off
- A head or an arm shot off, or a body blown to pieces, is so in every player's game now, also on a corpse someone shoots later and for who joins later.
  The engine rolls for it separately in each game, so friends saw a whole body where you saw the head go.
- Tested in two real games with limbs taken off by command: both ways round, on bodies and with the killing blow, and with the friend in the
  Pip-Boy (it comes off as they close it). Fixed there: a limb a friend took off a body later didn't come off in the game that had run the enemy.
- Not tested: limbs shot off with a real gun by a player, a player who joins later, ghouls and robots.

### Friends seen at work
- A friend at a workbench, a cooking or chemistry station, a power armor station or a terminal is seen working at it, and going through a box or
  a body or picking a lock is seen too. Before, they just stood there with "[in a menu]" over them.
- They play the game's own animation files for that furniture. Their figure is never put into the furniture: that had crashed the game.
- Tested in two real games in Sanctuary: cooking fire, armor bench (with a gun drawn before, too), weapons bench, chemistry station, a desk
  terminal, a dresser and a locked mailbox, looked at from four sides. Found and fixed there: the pose began six times as they settled at the
  bench, and the fire pushed the figure 40 units off its seat.
- Not tested: the power armor station (it opened no menu without power armor), wall terminals, a female character, a body on the ground.

### Found while testing
- **Fixed, found by reading the code:** over Steam, the party's goodbye would have been taken for the session's. Steam keeps messages nobody
  has read, so a friend's new connection would have ended at once. A test with a pretend Steam shows it before and after; not tried with real accounts.
- **Fixed:** when the host loads a save older than the shared world, the mod asks which to carry on with. The party's link closed before the host had
  answered, so friends tried to join too early and were told the address was wrong. It closes after the answer now. Seen working in two real games.
- One game stood still for 16 s in Direct3D while loading, with none of the mod's code involved. The processor was full with unit tests and a
  build at the time. Not seen before or since; to watch for on an idle PC.
- An invite accepted with the game closed can't be passed on: F4SE's loader refuses the lobby Steam adds to its command line.

### Voices from where friends stand
- A friend's voice comes from their side of the camera, a little duller behind you and dull through a wall. Out of range (from about 52 m of 60)
  or in another place they come over the Pip-Boy's radio, with a short breath of noise at its start and end (`bVoiceRadio`, on).
- Open mic sends only what is said: it learns the room's noise by itself and keeps the 200 ms before a word. Still off by default.
- The names of friends you hear talking show at the left edge, with their compass mark, and waves when it is the radio.
- Decided: voices play on a thread of their own, on one output. Turning your head is heard sooner, and a stutter no longer tears a voice.
- Decided: the stand-in's mouth stays still. No safe way to move it was found.
- Nothing on the wire changed, so an older version still hears and is heard.
- Fixed on the way: with 50 ms handed to Windows ahead of time, the output ran dry some 15 to 30 times a second in the game, which would have crackled. A
  program of its own never showed it. With 80 ms it ran dry not once.
- Tested with two real games on one PC, silent, with a buzz made in code as the friend's voice: the side as the camera turned, fading, radio on at
  54 m and off at 40 m, the radio from another place, muffling with the vault's walls and machines in between, the name on the HUD. The first voice of a session
  still stutters once.
- Not tested: anyone really talking to anyone (both copies share a Steam account), open mic and mic test with a real microphone in the game (the
  room was silent, so Steam gave nothing), and how any of it sounds.

### Walking Vault 111 together
- Setup: two real games on one PC, host and friend, driven by the dev channel's virtual pad and pictures of both windows.
- Fixed: the gear door opened only for the player who used the console. Now it opens for both. Seen twice with the friend at the console and
  once with the host: the other game's glass, klaxon, lights and door follow, and its console is dead afterwards.
- Fixed: a new name could give the character a new ID, and the host's session restarted on it. Seen: the host renamed Ann to Bea and the friend
  Cas to Dee. Both got a new ID, the friend stayed joined, the host's session went on in the new ID's file (the old one is kept), and each
  one's save made under the new ID loaded in the session without a question. A first name keeps the ID.
- Fixed: the clean Pip-Boy never reached the player who didn't use the console; the script calls did nothing. It is now given and put on by
  console commands, and the dusty one goes last. Seen once, for the friend after the host opened the door: all three steps within about 1.5 s
  of closing the Pip-Boy, which opens normally afterwards.
- Known leftover: "Pip-Boy was equipped" and "Pipboy Removed" show in the corner then.
- Seen: both walked from the open door to the lift and stood on it with the exit question; the first names and SPECIAL were set at that
  question. The host left first, the friend 4 minutes later. Out of Time's 10 and 15 came for each on their own arrival at the surface.
- Not played, but set by console or dev command: both were put in the door's room with `setpos` and `setstage 1CC2A 3`; the console was started
  with the dev `activate`; radroaches there were killed by console; the later names (Bea, Dee) came from `showspecialmenu` on the surface.
- Seen since (first note above was once, for the friend): the clean Pip-Boy given to a host who took the dusty one after the friend opened
  the door, and to a host who walked to the lift without any (one run each). On the wrist and opening normally both times.
- Seen: both leave on the lift at the same moment. Each sees the other the whole way up and at the top, both stand still where they arrive,
  and both get "Go home" and "Completed: Exit Vault 111".
- Fixed: a friend who came up later slid 170 units aside and dropped 300. The arrival's own script takes away the invisible floor its player
  stood on, and we shared that as an invisible wall taken down. Now each player keeps their own. Seen with the fix: the host up first, the
  friend about a minute later; both stand still at the same place, as a player alone does.
- A later one arrives inside a friend who never stepped off the spot. One step parts them.
- Explained: "one of the two test games was gone right after its start". The game doesn't start while another copy's window is up; both
  have to be started at the same moment. No fault of the mod.

### From the vault to the Museum of Freedom together
- Setup as above, builds from `3264b762` with the fixes here. Pad and scripts walk and shoot. For most of it the dev `netsim 60 15 1` was on (60 ms,
  15 ms jitter, 1 % loss); it only delays the movement of players and NPCs, not the other messages, so it is no full test of a real connection.
- Walked by both: the vault's surface to Sanctuary, and Sanctuary to Concord. In Concord both fought the raiders in the street, took a
  musket each and went into the museum. Its first three raiders fell too; the host went down there and the friend helped them up.
- Same in both games: Codsworth's place, his whole conversation (the friend sees the same four answers and "Tester1 is choosing"), the search,
  who is dead, Preston on the balcony and his words, "Out of Time" done and "When Freedom Calls" started. Out of Time's stages were at most
  about 1 s apart in the walked run.
- Fixed: Preston, going in from the balcony, was put back out by turns in each game, 17 times in 73 s, until both copies happened to be inside.
  Any NPC leaving through a door beside both players could do that. Seen with the fix, both players right below him: he goes in once in each
  game, 3.3 s apart, and stays in.
- Helped by console: `moveto`/`setpos` over a few places the test's own route-finding got stuck, vault conversation stages 70, 72 and 74 set, health
  raised to 250-400, pistols, ammunition and stimpaks given. The fix's three runs jumped to the street and killed its raiders by console.
- Not tested: the friend leading the talk with Codsworth; a real internet connection. The rest of the museum: next section.
- Fixed since: when Codsworth speaks to one player, the other's "Talk" did nothing, and nothing said why. It now says who the NPC is talking to, or,
  2.5 s later, whom it is busy with. The first seen with Moe in Diamond City; the second only by unit tests.
- Fixed since: the friend's choices lay over the name and keys at the crosshair. They sit above them now (seen).
- Open: Preston's copy waits outside while the player whose game should run him next has a menu open (seen: 45 s in the "give" menu; he went in
  8 s after it closed).
- Open: both games crashed at once (Fallout4.exe+0x33AC17, the game's own grass loading, none of our code on the stack) after a test script
  threw both players across the map twice within 2.5 s. Put down to that, not proven; not seen in play.

### "When Freedom Calls" together: the museum, the deathclaw and the walk to Sanctuary
- Setup as above, builds from `74a76398` with the fixes here, `netsim 60 15 1` on (it delays the movement of players and NPCs only).
- Same in both games: the museum's raiders dead; the friend leading Preston's and Sturges' talk, the host Preston's and Mama Murphy's after the
  fight, the other one seeing every choice; "Report back to Preston" and "Join Preston Garvey in Sanctuary"; 100 caps each.
- The roof: each player has their own frame, core and minigun, so nobody is left without. Taking the friend's leaves the host's there. No armour,
  no minigun, as in the game alone.
- The street: the same raiders, health and deaths; one deathclaw, coming out at the same second and place, mostly within 150 units, once about 800
  for a moment. It put the friend down (nobody helped in time), who loaded their save and was back in the same fight by themselves. The host killed it, dead in both.
- Fixed: the friend's "in the armour" and "minigun" stages could wait at the host for as long as the raider boss taunted from the street. Seen since:
  set at once, though it was not checked that he was taunting just then; that rule is proven by a unit test.
- Fixed: a friend beside Preston's group, the host over 2000 units off, was given them, and four of the five walked back to the museum. Seen since:
  they go on, the friend beside them and the host up to about 10000 units off.
- The whole walk to Sanctuary with the group: the same five at mostly under 100 units in both games, arriving over the bridge, their quest's stages 100 and 200
  in both, then about the houses. The host led Preston's closing talk, the friend seeing every choice: "When Freedom Calls" completed, "The First
  Step" begun and the first mark of "Sanctuary" (000AD463) set in both, within 12 s. That run was the friend's game running the group: the host was
  left in the museum by the test script and brought after them. A run with the host's game running four of them went well up to the bridge.
- Poses: none stuck. But Jun, Mama Murphy and Sturges sat down on the ground in Sanctuary in the friend's game while the host's copies of Jun and
  Mama stood and Sturges hung half seated, 15 s or more; once Sturges got up both were alike again. The host had heard of the seats. Fixed since, see below.
- Fixed since, see below: once the host's game has unloaded the group (seen with both players about 8000 units behind, and with the host alone about 10000 off), the
  friend's game runs them, with its own copy of the walk's scene still at its start: four of them turn back to Concord, and the two games have the
  group in different places meanwhile. Each game plays its own copy of a scene and nothing tells the other how far it is. A fix has to tell the scene's phase
  when an NPC is let go, and bring the other copy on to it or wait while that copy is behind; the engine's way to do that was not looked into far enough.
- Open, smaller: "Sanctuary"'s stages before its first objective (50, 60, 100) are not shared live; the deathclaw's grab is not shown to the friend; the
  dead lookout at the start of the street lay 2000 units apart (killed before the save).
- Tried and dropped: letting the dialogue menu look past a friend standing before the speaker. With a friend in power armour filling the view the
  choices came up without it as well.
- Helped by console: health 400, ammunition; `setpos`/`moveto` to the museum's upper floor, a raider, the basement, the roof and from there to the
  street and the door; the gate unlocked; an `activate` where no crosshair was; a few jumps along the road where the test's route-finding stuck.

### NPCs at their work, and what they do in between
- An NPC another game runs stood still at its counter, broom or bench, and through every idle. Now it works there with its tool in hand and
  plays the same idles as in the game that runs it.
- Setup: two real games on one PC in Diamond City's market, by day; pictures of the same NPC from the same place in both.
- Seen the same in both: Moe, Arturo and Myrna at their stalls, Polly carving, Pastor Clements sweeping (broom put away at once as he goes into a
  fight), Doctor Sun leaving his bench and coming back, residents at a cooking fire and an armor bench. Idles: a guard clapping and cheering
  (asked for by the console in the game that ran him); in 45 s of the market's own, 12 told, 12 heard, 8 played, 3 stopped.
- Friends at a workbench hold the bench's tool too: seen with the cooking fire's spoon; armor bench, weapons bench and chemistry station looked at again.
- Not seen: held poses (hands up, cowering) in a real encounter, a wall lean or newspaper a copy walks up to, women at work, robots.

### A friend's mines, and a review of the last days' features
- Friends see the mines a player has laid. Two real games in Sanctuary: a frag mine lay in the same spot in both (pictures); disarmed or blown up
  it was gone from the friend's game within about a second; the blast killed a radroach in both. Not tried: other mines, more than 16 at once,
  a friend joining later.
- Fixed after a review by a second Claude: an NPC's pose outlived a change of the game that runs it, or the session; hands up for over ten
  minutes never came down; a respawned NPC could miss the limbs of the one before; NPCs at a work spot couldn't be grabbed or finished off; two
  books that never emptied; a crash path when a limb comes off an NPC the engine isn't running.
- Seen: a guard cowering the same in both games, and up and back on his rounds when the friend left the session. The rest by unit tests or by
  reading only: the grab and the kill move at a work spot, and the limbs after a respawn, were not seen in the game.
- Snapping: a friend's floor and wall snap to the host's floor; the floor was built and stood there in both games. SYNCED.md said they didn't. New hooks written for it
  never fired, and it works the same without them, so they were taken out again. Not tried: conduits, fences, roofs.

### Preston's group no longer turns back, and NPCs sit as they do in the game that runs them
- The game that runs a scene's NPCs now tells the others how far the scene is; whoever takes the NPCs over goes on from there (`kScenePhase` 294).
- Seen in two real games, both ways round: both players left behind in Concord, the friend's game took Preston's group over in phase 10 instead of 3 and
  nobody turned back; the stop at the statue changed hands in the middle and went on; the walk ended in Sanctuary, and as the host took the settlers
  over there, its leftover walk was ended and they stayed. Starting a scene that never began here was only seen in unit tests.
- Sitting: a copy whose own scene stood still here was never put in its seat. It is now. Seen in Sanctuary: Sturges, Mama Murphy and Jun sat down
  and got up within a moment of the game that ran them. New: a copy that sits while its owner's stands is stood up after 3 s (tried by
  putting Sturges in a chair by hand).
- Left as it is: a settler whose place differs by more than 4096 units between the two saves (Marcy, 5267) lives their own life in the friend's game
  until the player who runs them is near. Upstream's rule. Jun once stuck behind a guard rail in the host's own game: the game's own path finding.

### Updating from the main menu
- UPDATE MOD stands under MULTIPLAYER when a newer release is out. It downloads the files, checks each, swaps them while the game runs; the next start is the
  new version. Settings are never touched. Mod Organizer 2 users get the download page instead.
- Tested in one real game against a local folder as the release: the row, the page, a damaged download (nothing changed), the update (26 files swapped,
  the settings file the same to the byte), the restart (new files in use, old ones cleared). Quit had been pushed out of the menu's nine rows: there are ten now.
- Against the real GitHub only "no release is out" was seen: the repository is private and has no release. `tools/publish.ps1` makes one; it waits for Cole.
- Not tried: a real download over the internet, Vortex, Mod Organizer 2, a mouse click on the tenth row.

### A vote on answers, and Extended Dialogue Interface
- `bTalkVotes`, a host setting, off by default (Cole's wish): friends beside the one who talks have 10 s to pick an answer, the most votes win, the talker's
  own pick on a tie. Nothing is said before the talker has picked.
- With Extended Dialogue Interface friends should see its whole lines, and suggest or vote on them (its interface was read, no code was taken: it has no licence).
  Not for lists of more than four answers.
- Tested in two real games with Codsworth: the countdown, a tie (the talker's pick), the time running out, a changed vote, a talk ended in the middle of a
  vote, the setting turned off in the menu as the session runs. With a scripted third player: two friends outvote the talker, who is told so.
- The same with XDI 1.11.240, on both sides and on the talker's only: friends see the whole lines in the talker's order. XDI is not in Cole's own game.
- Not tried: lists of more than four answers, keyboard and mouse picks in XDI's list, a friend with a menu open other than the favorites. The game offers
  answers only to a player who looks at the speaker from a step away: a test that stood inside Codsworth got none, with and without XDI.

### 0.45.0 is published
- With Cole's OK: the repository is public, `coop` is its default branch, and v0.45.0 (build 16e114b) is on its releases page. Downloaded without an account:
  the same file. Upstream's GitHub Actions workflows are switched off in the repository's settings; they were theirs, one uploads to Nexus.
- Not tried: the update button against the real page, which needs a version after this one.
- Not on Nexus. Nothing was posted anywhere else.

### Next
1. A session with a friend over Steam.
2. The update button against the real page, with the next version.
3. Full Dialogue Interface is not looked at yet.
