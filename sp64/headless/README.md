# Headless games on Linux

Change the DLL or its SQL, build, make the database and play a game on an x86-64 Linux machine, without Windows, a
display or an installed game. The programs are the ones of `sp64/`: the same `server.exe` and the same x64 game core,
compiled with clang-cl and started with Wine. Nothing here changes the Windows build.

## Once per machine

Ubuntu 24.04, x86-64, 4 GB of memory, 5 GB of disk. As root:

```sh
apt-get update && apt-get install -y --no-install-recommends python3 git openssh-client ca-certificates gcc libc6-dev cmake ninja-build clang-19 clang-tools-19 lld-19 llvm-19 wine wine64
```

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
H="python3 sp64/headless/headless.py"
$H build                              # server.exe and the core, 2 to 5 minutes. Afterwards: $H build --what core
$H database --mod "<Super Power>" --mod "<Barbarian King>"      # one second
$H play --steps 30                    # a new game on a tiny map with fixed seeds
$H play --steps 20 --save t20         # prints the path of t20.Civ5Save
$H play --load <t20.Civ5Save> --steps 10
$H play --steps 1 --check my_test.lua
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

To find the turn in which two builds start to play differently:

```sh
$H play --steps 60 --setup sp64/headless/turns.lua      # with each build, note the folders
$H compare <folder A> <folder B>
```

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

**Compiler.** On Windows `build.py` lets MSVC compile `CvGame.cpp`, because clang-cl with optimization leaves a trap in
the constructor of `CvGame`. MSVC does not run on Linux, so here clang-cl compiles this one file without optimization.
The games above show no difference from it. If a game on Windows ever differs, look at this file first.
`--config fast` is the release build without optimization over the whole program. Do not measure speed with it.

**Not covered:** rendering, UI, the 32-bit proxy, multiplayer over a network, scripts that a mod adds to the game's UI.

## Other machines

ARM64 is not supported. `deps/vp64build-rel.tar.gz` holds x64 libraries only. An ARM machine needs either an emulator for x86-64
programs, or ARM64 builds of these libraries (`SP64_ARCH=arm64`, see `build_sp64_arm64.cmd`) and an ARM64 Wine. Neither was tried.

## Tests

`python3 -m unittest discover -s sp64/headless/tests` needs neither the files of the game nor Wine.
