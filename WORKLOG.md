# Work log

What was changed and decided in this project, newest first. Local only: nothing has been pushed or published.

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

### Next
1. Review and merge Astra's work, then test it in the game.
2. Check the walk/run flicker.
3. See whether the mod can prevent or survive the audio freeze: anyone switching headphones could hit it.
4. Co-op feel: shared conversations and the Vault 111 opening.
