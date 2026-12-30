# Headless games on Linux

Change the DLL or its SQL, build, make the database and play a game on Linux or on a Mac, without Windows, a
display or an installed game. The programs are the ones of `sp64/`: the same `server.exe` and the same 64-bit game core,
compiled with clang-cl and started with Wine. Nothing here changes the Windows build.

The machine decides the target: x64 programs on x86-64, ARM64 programs on ARM64. Nothing is emulated.

## On a Mac

The same commands work on a Mac. They run in a Linux container, which the first one makes. Install [OrbStack](https://orbstack.dev)
or Docker Desktop, put the [files of the game](#the-files-of-the-game) into `~/sp64-headless/data`, then:

```sh
export SP64_SRC=<checkout or worktree>      # default: the checkout that holds these tools
hl() { python3 <checkout>/sp64/headless/headless.py "$@"; }
hl prepare --accept-license                 # once. Accepts Microsoft's license, see below
hl build                                    # afterwards: hl build --what core
hl database --mod "<Super Power>" --mod "<Barbarian King>"
hl play --steps 30
```

- **Processor:** the container uses 4 cores for everything that runs in it at the same time. `export SP64_CORES=8` changes that,
  also for a running container.
- **Files:** the container sees the home folder read-only, so every path is the same on both sides. A path outside of it,
  like `/tmp`, does not work. Results are in `~/sp64-headless/<checkout>-<hash>/`: `build`, `play.db`, `runs`. Each checkout has its own.
- **Uncommitted changes** are built as they are. Linked worktrees work.
- **Times** on an Apple M5 Pro with 4 cores: `prepare` 3 to 5 minutes, the first `build` 1.5 minutes, `build --what core` 35 seconds, 30 turns
  on the tiny map 2.5 seconds and on the standard map 3.5 seconds.
- **Speed:** here the server keeps the lock that SQLite otherwise takes and gives back for every query (`db_keep_lock=1` in
  `server.cfg`). The turns take a third less time, and as long as in Windows on the same Mac. The game is the same.
  `export SP64_DB_KEEP_LOCK=0` turns it off.
- **To free the memory:** `docker stop sp64-headless`. The next command starts it again. This ends a game that waits for orders.
- `docker rm -f sp64-headless` and `docker volume rm sp64-headless` remove the container and the Windows headers.
- `export SP64_CONTAINER=<name>` uses another container and volume, for example so that a long build does not disturb a measurement.

## Once per Linux machine

Ubuntu 24.04, x86-64, 4 GB of memory, 5 GB of disk. As root:

```sh
apt-get update && apt-get install -y --no-install-recommends python3 git openssh-client ca-certificates gcc libc6-dev cmake ninja-build clang-19 clang-tools-19 lld-19 llvm-19 wine wine64
```

On ARM64 take Debian 13 with the same packages. The Wine 9.0 of Ubuntu 24.04 does not start there.

As any user, in the checkout:

```sh
export SP64_DATA=/path/to/the/files/of/the/game      # see below
python3 sp64/headless/headless.py prepare --accept-license
```

`prepare` downloads the Windows headers and libraries from Microsoft with [xwin](https://github.com/Jake-Shadle/xwin)
(about 650 MB). `--accept-license` accepts [Microsoft's license](https://go.microsoft.com/fwlink/?LinkId=2086102) for
them. Do not commit or pass on these files. After `prepare` nothing needs a network.

| Variable | Meaning | Default |
|---|---|---|
| `SP64_DATA` | Folder with the files of the game | none |
| `SP64_SRC` | Checkout to build and play | the checkout that holds these tools |
| `SP64_WORK` | Everything that is made: headers, Wine, build, database, runs | `~/sp64-headless` |

With `SP64_SRC` the tools of one checkout work on another one, for example on a branch that does not have them.

## Change, build, play

```sh
hl() { python3 sp64/headless/headless.py "$@"; }
hl build                              # server.exe and the core, 2 to 5 minutes. Afterwards: hl build --what core
hl database --mod "<Super Power>" --mod "<Barbarian King>"      # one second
hl play --steps 30                    # a new game on a tiny map with fixed seeds
hl play --steps 20 --save t20         # prints the path of t20.Civ5Save
hl play --load <t20.Civ5Save> --steps 10
hl play --steps 1 --check my_test.lua
```

- **C++ changed:** `build --what core`. A mistake is printed as `file(line,column): error: ...` with exit code 1.
- **SQL or XML changed:** `database`. It always contains the mod `(1) CIV5MPDLL` of the checkout. `--mod` adds the
  project folder of another mod, the one with the `.civ5proj`, or a packed mod with a `.modinfo`, in the order in which
  the game would activate them. `--sql FILE` runs a file after all mods, for the settings of a test. A mistake is printed as
  `mod/file:line: message` with the statement, the exit code is 1 and the last good database stays as it is.
- **A new column** needs both: the core reads it at start and fails if the database does not have it.

`play` prints one line of JSON. The game passed if the exit code is 0 and `ok` is true. `error` says why not, `folder`
holds `launcher.log` and `run/` with `server-report.txt`, `server.log`, `Logs/Lua.log` and `final-summary.txt`. All
options of [`check_core.py`](../server/README.md#core-regression-tests-without-the-game-client) work, such as `--spec`
for another map or `--setup` for Lua before the first turn. In Lua, `assert` and `error` fail the run and
`print("CHECK ...")` shows a value in the JSON.

A game can end early, for example when player 0 has lost its last city. Such a run does not
pass and `server-report.txt` says `GAME OVER`. For longer games use `--spec sp64/server/specs/continents-standard-fixed-seed.json`.

## Play the human side

The game waits for an order, you choose from a menu, and the game shows the next menu. The other civilizations are played
by the AI of the game. Your side has no autoplay.

```sh
hl play --player external --steps 20 --spec <checkout>/sp64/server/specs/continents-standard-fixed-seed.json --sp-lua "<Super Power>"
hl order <folder> --pick SEQ CHOICE     # one order, returns with the next menu
hl order <folder> --do "move 16385 (10,33)" "skip 24578" "research TECH_POTTERY" end      # several orders by their text
hl order <folder>                       # the open menu again
hl order <folder> --stop                # save the game in this turn and end it
```

`play` starts the game in the background and prints its folder and the first menu. `<checkout>` is the one of `SP64_SRC`.
`SEQ` is the number in the line `seq N, choose one:`, `CHOICE` the number in front of an option. A wrong or old number changes
nothing and gives exit code 1. **The numbers of the options change after every order.** For several orders at once use `--do` with the
beginning of the text of each option, in whole words. It stops at the first text that does not fit exactly one option, says which, and shows the menu.

- **The menu** shows only what your civilization sees. First the state of the turn, your cities and units, then the options:

  | Option | Meaning |
  |---|---|
  | `move`, `attack` | go one tile, or attack the enemy on it. A move names the tile, `reveals N` counts the unknown tiles around it, `can improve it` marks work for a worker |
  | `shoot`, `bombard` | ranged attack of a unit, of a city |
  | `found`, `build`, `promote` | found a city, improve the tile, take a promotion |
  | `skip` | nothing more this turn. A damaged unit heals. It gets no other order in this turn |
  | `train`, `construct` | for a city that makes nothing, with the turns that it takes |
  | `research`, `free_tech`, `branch`, `policy`, `pantheon` | when there is something to choose. `branch` opens a policy tree |
  | `answer` | a leader of the AI wants something. The line `leader ...` says what. Answer first, then the other options come back |
  | `end` | ends the turn. It appears only when nothing is left to choose |

- **After `end`** the menu can still show the same turn, for example when an enemy comes near a worker and stops its work. Give the orders and `end` again.
  While leaders wait, the menu can show the old turn too. The new turn begins after the last answer.
- **Cities and units** have separate numbers, so a city and a unit can have the same one. `no way to` lists the tiles next to a unit
  that it cannot enter now. Enemies are shown only next to your units and as targets of `shoot` and `bombard`.
- **Units:** `moves` counts tiles of flat land, below 0 after rough land. A unit that builds has no options until it is finished.
  Enemies are shown as `[type of owner strength damage]`. `owner` is a player: 0 is you, 63 the barbarians, 22 to 62 are city-states.
- **The map:** north is y + 1. In odd rows (y) tiles are half a tile further east.
- **Nothing reports events.** Compare your units, gold and cities with the last menu to see losses, ruins and rewards.
- **`--sp-lua`** runs the gameplay scripts of Super Power, its project folder is the same as for `database --mod`. Without it the
  game has only the rules of the database and of the DLL.
- **At the end**, after `--steps` turns or `--stop`, the last call prints the line of JSON of `play`. `orders` is the journal of
  all orders and `checkpoint` the save. Go on with `hl play --player external --load <checkpoint> --steps 20 --sp-lua "<Super Power>"`.
- **If the game fails**, `autosave` in the JSON is the save of the start of the last turn. Load it in the same way.
- **`hl order <folder> --json`** prints all fields of the menu, also the land around units that need no order.
- The game waits for up to seven days, `--timeout SECONDS` changes that. Several games can run at the same time.
- Server and scripts come from `SP64_SRC`. For the core of a checkout without these functions, build it as usual, then set `SP64_SRC` to a
  checkout that has them, `build` there once, and play with `--core <results>/build/core/CvGameCore_Expansion2.dll --db <results>/play.db`,
  where `<results>` is the folder of the older checkout with its build.

There is no menu for: starting diplomacy, accepting trades (they can only be refused), trade routes, religions after the pantheon,
specialists, gold purchases, great people, roads, a move over several tiles, or a change of the current production or research. If
the game demands such a choice before the end of the turn, the run fails and says `unsupported end-turn blocker`.

## Compare two builds

To find the turn in which two builds start to play differently:

```sh
hl play --steps 60 --setup sp64/headless/turns.lua      # with each build, note the folders
hl compare <folder A> <folder B>
```

## The package

`package` makes the complete mod `(1) CIV5MPDLL` for the game on Windows on ARM: proxy, helper, `shell_composite.dll`, the ARM64 server and
core, the 32-bit core, `purity.tsv`, `shell_composite.sha256` and the `.modinfo`. It needs no Windows and no files of the game. It
runs on ARM64 only, so on a Mac with an Apple processor or on ARM64 Linux.

```sh
hl package --accept-license --settings "<package that is in use>"      # afterwards without --accept-license
```

- **It installs nothing.** The last line is the folder of the mod, below `package/MODS` in the results of the checkout. `package.json`
  next to `MODS` has the commit, the times, the settings that were taken over and the SHA-256 of every file.
- **`--settings`** names the folder of a package with `purity.tsv`. What its owner has changed against the source of that package stays:
  options in `CustomModOptions.xml`, `sp64proxy.ini`, `shell_composite.ini` and `release-options.txt`. Every change is printed. Without it the
  package has the settings of `release.ps1`, with `mode=off`.
- **`--accept-license`** accepts the licenses of the Visual Studio Build Tools and of the Windows SDK, only for the first call. It downloads
  Microsoft's ARM64 compiler, its libraries, `fxc.exe` and `mt.exe` into the volume of the container, with fixed checksums. They run under Wine.
- **`civ5_mod_builder`** writes the `.modinfo`: a checkout of `vscode-civ5-mod-builder` next to the checkout of the DLL, or `--builder DIR`.
- **Commit first.** The version strings and `purity.tsv` name the commit. With uncommitted changes the string says `Dirty`.
- **Time** with 4 cores: 4 minutes. The first time downloads about 2 GB more.
- A step that fails prints the end of its log. All logs are in `package/*.log`.

The scripts of the Windows build do the work, `build_x86.py` and `build_linux.py --msvc` only supply what Windows has. Compared with a package
that the Windows build made from the same commit (6e710f21): the same files and the same `.modinfo` except for the checksums of the programs. In
the proxy, the helper, `shell_composite.dll` and the ARM64 libraries the code is equal byte by byte. In the server and the core all functions are equal, only
addresses and the order of functions in the core differ. The rest is time stamps, PDB identifiers, the names that the compiler derives
from paths, and the order of two sections in the proxy, because Wine's `mt.exe` appends the manifest. The 32-bit core comes from another linker, `lld-link`
instead of `link.exe`, and is **not tested**. `compare_pe.py A B` makes such a comparison of two programs or folders.

The clang of Debian takes `i686` for 32-bit programs, the one of LLVM `pentium4`. The scripts set it, otherwise the proxy and the helper become other programs.

## The files of the game

The database of the plain game and its Lua files belong to the publisher of the game and are not in this repository.
`SP64_DATA` names a folder with them:

```
game/game.db, game/game-texts.db     base game, all DLC and Brave New World, without mods
assets/Assets/...                    all .lua files and the .Civ5Pkg files of the DLC, in their folders
SHA256SUMS                           optional, checked by prepare
```

The `.lua` files are map scripts and what these include. A new game on `Continents.lua` reads eight of them: `Continents`,
`FractalWorld` and `TerrainGenerator` of the base game, and `MapGenerator`, `AssignStartingPlots`, `FeatureGenerator`,
`MapmakerUtilities` and `NaturalWondersCustomMethods` of Expansion2. A loaded save reads none. Other maps need others.

If they are in a private Git repository, clone it at a fixed commit. A cloud agent needs **read-only** access to that
one repository: a read-only deploy key, or a fine-grained token with only `Contents: Read`. Give it to the agent as
a secret of its environment, never in a file of a checkout, in an image or in a log.

Whoever has the complete edition of the game can make the files:

1. Start the game once. It writes `Documents/My Games/Sid Meier's Civilization 5/cache/Civ5CoreDatabase.db`.
2. `python3 make_snapshot.py --assets "<game>/Assets" --core "<that file>" --out <data>/game`
3. Copy all `*.lua` and `*.Civ5Pkg` files of `<game>/Assets` with their folders to `<data>/assets/Assets`.

## How exact is it

**Database.** Snapshot plus InGame Editor+ 47, CIV5MPDLL 72, Super Power 11 and Barbarian King 1 was compared with the
database that the game itself wrote with these mods. Table definitions, rows and the order of the rows are equal, except:

- 69 rows of `Defines` and one value of it, and `Resources.ResourceUsage`: the DLL writes them at start, also here.
- `MapScripts` and its two option tables: the game fills them for its setup screen. Neither core nor server reads them.
- `ScannedFiles`: file times of one installation, left empty.
- `ArtDefine_StrategicView`: the same rows in another order. Pictures only.
- Texts: the same keys in English and Simplified Chinese, but 11 and 5 of them have another wording. The server does not read them.

The order of rows comes from SQLite. The game has version 3.7.17, newer ones store ten tables in another order, among them
the free promotions and upgrades of units. So the tools compile 3.7.17 from `deps/` with the C compiler of the machine.

**Game.** `turns.lua` and `compare` show the same game line by line, with equal final summaries, for

- one core built on Linux, played with Wine and on Windows: 60 turns on the tiny and the standard map;
- one commit, built and played on Linux, and built and played on Windows: the same two games;
- the same two builds with Wine: 100 turns on the standard map with two pairs of seeds;
- ten runs of one build with Wine: 100 turns on the standard map.

The server was the one built on Linux in all of them.
"Windows" is the x64 emulation of Windows 11 on ARM, and Linux an amd64 container on an Apple processor. A computer with
an x86-64 processor was not tried.

The ARM64 programs were compared on an Apple processor with 30 turns on the standard map and `--config release`: built in the
container and on Windows 11, each of the two played in the container and on Windows. All games are equal line by line.

On ARM64 Windows also takes `CvLocalization` from MSVC. `build` compiles it with clang-cl, [`package`](#the-package) with MSVC.

**Compiler.** On Windows `build.py` lets MSVC compile `CvGame.cpp`, because clang-cl with optimization leaves a trap in
the constructor of `CvGame`. `build` does without MSVC and lets clang-cl compile this one file without optimization, `package` uses MSVC.
The games above show no difference from it. If a game on Windows ever differs, look at this file first.
`--config fast` is the release build without optimization over the whole program. Do not measure speed with it.

**Not covered:** rendering, UI, the 32-bit proxy, multiplayer over a network, scripts that a mod adds to the game's UI.

## ARM64

`deps/vp64build-rel.tar.gz` holds x64 libraries only. On ARM64 `build` compiles these libraries itself in some seconds, with the
source of protobuf 2.5.0 that `prepare` downloads. ARM64 needs Wine 10. A core for ARM64 does not run in a game of x64 programs.

## Tests

`python3 -m unittest discover -s sp64/headless/tests` needs neither the files of the game nor Wine.
