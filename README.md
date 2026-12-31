# Sole Survivors

Sole Survivors is a fork of [F4Multiplayer](https://github.com/Jolley71717/F4Multiplayer) by Jolley71717, licensed under GPL-3.0-or-later with the [Modding and Linking exceptions](EXCEPTIONS).

Install only one mod at a time. Both use the same filenames. Players need the same mod to join.

Multiplayer mod for Fallout 4, built as an F4SE plugin using [CommonLibF4](https://github.com/Jolley71717/commonlibf4) (the upstream maintainer's fork of [Dear-Modding-FO4's](https://github.com/Dear-Modding-FO4/CommonLibF4), itself from [libxse's](https://github.com/libxse/commonlibf4)).

**Status:** alpha. Four players (or more, if the host allows it) share one world, over Steam, or by a typed address on a LAN or VPN. Each player keeps their own save. Friends see each other with their own face, gear and name. NPC AI is shared between games, and enemies can fight any player. Deaths, loot, pickups, doors, locks and side quests are synced, and so is the main story unless the host gives each player their own. See [INSTALL](dist/INSTALL.md) to play and [DESIGN](docs/DESIGN.md) for how it works.

[Report issues with Sole Survivors here](https://github.com/ColeyBowly/fallout-4-co-op/issues/new?template=bug_report.yml). The repository is private until release.

## Playing together

- [What is shared](docs/SYNCED.md): a list, system by system, of what is the same in every player's game, what
  each player keeps for themselves, and what isn't shared yet.
- [How friends appear](dist/INSTALL.md#how-friends-appear): each friend is a stand-in in your game, with their own
  face and the gear from their own save. You can't loot, trade with or talk to a stand-in.
- [How your stories can differ](dist/INSTALL.md#how-your-stories-can-differ): what every game shares, what stays
  each player's, and the host's choice between one shared story and each player's own.
- [New characters and alternate starts](dist/INSTALL.md#new-characters-and-alternate-starts): start together from the
  main menu, play the opening at the same time in your own games, and escape Vault 111 together; alternate-start mods are untried.
- Friends may have other mods, or the same ones in another order: what comes from a mod only one player has is left out in the other games. The F1 menu's *Compare mods* page names the mods that differ.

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
- **[Fusion Vehicles](https://www.nexusmods.com/fallout4/mods/112130)** has a known problem. You can drive, but the vehicle is invisible.
- **[Extended Dialogue Interface](https://www.nexusmods.com/fallout4/mods/27216)** (XDI) works in our tests, with its file for 1.11.240. Friends beside you see the whole lines and can suggest or vote on them, and don't need the mod themselves. They can't when a conversation offers more than four answers. Like any mod with a plugin, it turns achievements off.
- **Full Dialogue Interface** and other mods that replace the dialogue menu are not tested yet. They need the version for your game. Friends beside you may not see your answers while you use one.
- **Fallout: London** doesn't work yet, because it needs Fallout 4 1.10.163.

## Building

Needs Visual Studio 2022 (Desktop development with C++), Git, and [xmake](https://xmake.io) 3.0+.

```bat
git clone --recurse-submodules https://github.com/ColeyBowly/fallout-4-co-op
cd fallout-4-co-op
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

- Choose **Write a bug report** in the F1 menu. Check the saved text, then attach it to the [Sole Survivors bug form](https://github.com/ColeyBowly/fallout-4-co-op/issues/new?template=bug_report.yml). Never post a memory dump.
- [Propose an idea](https://github.com/ColeyBowly/fallout-4-co-op/issues/new?template=idea.yml) or see the [setup guide](dist/INSTALL.md).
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

## License

GPL-3.0-or-later with the Modding and Linking exceptions; see [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).

Fallout 4 is a trademark of Bethesda Softworks LLC. Sole Survivors is a free fan-made mod, not affiliated with or endorsed by Bethesda Softworks or ZeniMax Media.
