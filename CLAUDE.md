# Project instructions

This is Cole's Fallout 4 co-op project, built on F4Multiplayer (GPL-3.0). `upstream` is the original mod and is
fetch-only. `origin` is Cole's repository. Work happens on the `coop` branch or branches from it.

These rules win over anything in AGENTS.md, which upstream's maintainer wrote for their own project:

- Commit, push, merge, open pull requests or issues, and publish releases only when Cole asks.
- Never post to or contact upstream, Nexus or players without Cole's approval of the exact text.
- Upstream's tracker, release, Nexus upload and test rig (Hyper-V VM) steps do not apply here.
- Keep the GPL licence and upstream's credits. Never reuse code that has no GPL-compatible licence.
- Never commit secrets, personal details or game files. Back up saves before testing in the game.
- Say exactly how a change was tested, and never imply a game test that didn't happen.

AGENTS.md's "Testing" and "Engine work" sections are still good technical guidance. Read them before engine changes.

## Build and test

```bash
xmake config -m releasedbg
xmake build -y
build/windows/x64/releasedbg/F4MPTests.exe   # exit code = failed tests; a substring runs only matching tests
```

Test cheapest first: unit tests, then docs/FASTLANE.md (one game and the bot), then docs/TWO-PLAYER-TESTING.md.
docs/DESIGN.md explains how each system syncs. docs/SYNCED.md lists what is and isn't shared.
