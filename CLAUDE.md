# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

CIV5MPDLL is a Civilization V DLL mod framework based on whoward69's DLL-VMC v97. Its key innovation is the `SendAndExecuteLuaFunction` system that enables multiplayer synchronization for mods by broadcasting Lua-C++ calls across all clients.

## Core Architecture

### 1. Database-Driven Architecture

The game uses SQLite database to store all configuration data. Key components:

- **Database Tables**: Define game rules (Units, Buildings, Promotions, etc.)
- **Info Classes**: C++ classes that load and cache database data (e.g., `CvUnitEntry`, `CvBuildingEntry`)
- **Global Context (GC)**: Singleton providing access to all loaded game data

### 2. Main Game Classes

**CvGame** - Central game manager
- Controls turn processing, victory conditions, game state
- Singleton accessed via `GC.getGame()`

**CvPlayer** - Represents each civilization
- Contains cities, units, techs, policies, religions
- AI subsystems (Military, Economic, Diplomacy, Grand Strategy)

**CvCity** - Individual city management
- Buildings, citizens, production, yields
- Components: `CvCityBuildings`, `CvCityCitizens`, `CvCityReligions`

**CvUnit** - Military and civilian units
- Movement, combat, promotions, missions
- Mission queue for AI automation

**CvPlot** - Map hexagonal tiles
- Terrain, features, improvements, resources
- Unit presence and visibility

### 3. Modding Framework

**CustomMods System**
- Runtime feature toggles stored in `CustomModOptions` database table
- Options loaded via `gCustomMods.isOPTION_NAME()` checks
- Defined in `CustomMods.h` with `MOD_OPT_DECL` macros

**Lua Integration**
- C++ classes exposed through `CvLua*` wrappers
- Static and instance methods registered for Lua access
- Event system for mod callbacks

**Multiplayer Synchronization (CIV5MPDLL Specific)**
- `SendAndExecuteLuaFunction` broadcasts function calls to all clients
- Uses Protocol Buffers for serialization
- Available on Game, Map, Unit, Player, Plot, City objects

## Adding New SQL Fields - Step by Step

When adding a new database field (e.g., `NumSpyStayAttackMod`), modify these files:

### 1. SQL Definition
**File**: `(1) CIV5MPDLL/DB/NewTableChanges.sql`
```sql
ALTER TABLE UnitPromotions ADD 'NumSpyStayAttackMod' INTEGER DEFAULT 0;
```

### 2. Info Class (Database Reading)

For **UnitPromotions** example:

**CvPromotionClasses.h**
```cpp
private:
    int m_iNumSpyStayAttackMod;
public:
    int GetNumSpyStayAttackMod() const;
```

**CvPromotionClasses.cpp**
```cpp
// Constructor initialization:
m_iNumSpyStayAttackMod(0),

// In CacheResults():
m_iNumSpyStayAttackMod = kResults.GetInt("NumSpyStayAttackMod");

// Getter implementation:
int CvPromotionEntry::GetNumSpyStayAttackMod() const {
    return m_iNumSpyStayAttackMod;
}
```

### 3. Game Logic Integration

**CvUnit.h** (for unit-level tracking)
```cpp
private:
    int m_iNumSpyStayAttackMod;
public:
    void ChangeNumSpyStayAttackMod(int iValue);
    int GetNumSpyStayAttackMod() const;
```

**CvUnit.cpp**
```cpp
// Constructor (with sync archive for MP):
m_iNumSpyStayAttackMod("CvUnit::m_iNumSpyStayAttackMod", m_syncArchive)

// Initialize in init():
m_iNumSpyStayAttackMod = 0;

// Change/Get methods:
void CvUnit::ChangeNumSpyStayAttackMod(int iValue) {
    m_iNumSpyStayAttackMod += iValue;
}
int CvUnit::GetNumSpyStayAttackMod() const {
    return m_iNumSpyStayAttackMod;
}

// In processPromotion():
ChangeNumSpyStayAttackMod(thisPromotion.GetNumSpyStayAttackMod() * iChange);

// Serialization (read/write methods):
kStream >> m_iNumSpyStayAttackMod;
kStream << m_iNumSpyStayAttackMod;
```

### 4. Apply Game Effect
Use the value where needed, e.g., in combat calculations:
```cpp
if (iNumSpyStayAttackMod != 0 && GET_TEAM(getTeam()).HasSpyAtTeam(pDefender->getTeam())) {
    iModifier += iNumSpyStayAttackMod;
}
```

### 5. Lua Binding (Optional)
**CvLuaUnit.h**
```cpp
static int lGetNumSpyStayAttackMod(lua_State* L);
```

**CvLuaUnit.cpp**
```cpp
// Register in RegistInstanceFunctions():
Method(GetNumSpyStayAttackMod);

// Implementation:
int CvLuaUnit::lGetNumSpyStayAttackMod(lua_State* L) {
    CvUnit* pkUnit = GetInstance(L);
    lua_pushinteger(L, pkUnit->GetNumSpyStayAttackMod());
    return 1;
}
```

## Key Patterns

### Boolean Promotions
For stackable boolean effects:
```cpp
// Use counter instead of bool
int m_iImmueMeleeAttack;

// Check method:
bool IsImmueMeleeAttack() const { 
    return m_iImmueMeleeAttack > 0; 
}

// In processPromotion:
ChangeImmueMeleeAttackCount(thisPromotion.IsImmueMeleeAttack() ? iChange : 0);
```

### Database Value Types
- `GetInt()` - INTEGER columns
- `GetBool()` - BOOLEAN columns (0/1)
- `GetText()` - TEXT columns
- `GetFloat()`/`GetDouble()` - Floating point

### Multiplayer Sync
For unit member variables, use sync archive:
```cpp
m_iValue("CvUnit::m_iValue", m_syncArchive)
```

## Release Forms and Bit-Width Lines

Both widths build from the same branch; there are no separate 32-bit and 64-bit branches. In this fork
current work is on `dev` and the default branch is `master`. The 64-bit core has debug and release
configurations, the 32-bit DLL is release only. Both feed the two distribution forms (A: mods loaded from
MODS; B: pseudo-DLC built with MultiPlayer ModsPack Maker-SP, merged database + manual InGame Lua mounting).

- 32-bit is built by `release.cmd` (`release.ps1` -> `tools/build32_clang.py`: clang-cl `-m32`, open
  FireWorks stubs) and ships as `DLL\CvGameCore_Expansion2_x86.openfires.dll`.
- 64-bit is built by `build_x64.cmd release|debug` and needs the **64-bit plugin**: the 32-bit proxy
  `CvGameCore_Expansion2.dll`, `sp64helper.exe`, `sp64proxy.ini`, `shell_composite.*` and
  `SP64\{server.exe, CvGameCore_Expansion2_x64.dll, CvGameDatabase_x64.dll, CvLocalization_x64.dll,
  lua51_x64.dll, purity.tsv}`. `build_sp64.cmd` builds the release plugin and the x64 core together.
  Plugin and x64 DLL must use the same configuration (dbg with dbg, rel with rel); `purity.tsv` must be
  regenerated for each new x64 DLL (a mismatch only drops the pure-getter fast path, it does not crash).
- "VP64" is the old name of the plugin, now "SP64". It survives in some file, folder and variable names
  (`BuildTemp\vp64-kit`); it is not a distribution form and not tied to one deployment.
- CI: `.github/workflows/build.yml` builds both widths and packs the mod, `build-sp64.yml` only the 64-bit
  side. Neither starts by itself for `dev`: run them by hand (workflow_dispatch) on the branch.
- Linux and Mac (headless games, no Windows): `sp64/headless/README.md`.

## Build Instructions

```bash
# Update version information
cd CIV5MPDLL
update_commit_id.bat

# 64-bit release: the plugin and the x64 core in one command
build_sp64.cmd
# Output: BuildTemp/vp64-kit (the plugin) and BuildOutput/VS2022_Releasex64/CvGameCore_Expansion2.dll
# (in the plugin as SP64\CvGameCore_Expansion2_x64.dll)

# 32-bit release, after build_sp64.cmd (-SkipX64 reuses its x64 core and plugin)
release.cmd -SkipX64
# Output: %TEMP%\mpdll32-release\CvGameCore_Expansion2.dll (change with -Out32), copied with the plugin
# into (1) CIV5MPDLL\DLL. Add -Pack to pack the mod into the game's MODS folder.

# Only the x64 core: build_x64.cmd release|debug, or Release|x64 / Debug|x64 in CvGameCoreDLL.vs2022.sln
# (NMake project CvGameCoreDLL_x64 -> build_x64.cmd; the solution has no Win32 configuration).
# Output: BuildOutput/VS2022_Releasex64 or VS2022_Debugx64. The toolchain is sp64/ in this repository
# (override: SP64_TOOLCHAIN), the release stubs are the ones build_sp64.cmd extracts (override: SP64_STUBS).
# First Debug|x64 use: build_x64.cmd deps-debug (debug stubs + CvGameDatabase/CvLocalization + protobuf,
# ~10 s; VPDEBUG changes FAutoVariableBase, so a debug DLL must link debug stubs). It needs SP64_PROTOBUF_LIB=
# <repo>\BuildTemp\vp64build-rel\stubs\libprotobuf-lite-x64.lib, which build_sp64.cmd extracts.
# The x64 build is not reproducible (COFF timestamps) and the headless final-summary is per configuration
# (release E68C5E9E..., debug BA95AA91...: stable per binary, different across configs): compare equivalence
# within one configuration, use release for regressions.
```

**Prerequisites**: LLVM 19.1.7 (CI sets `SP64_LLVM_BIN` for x64 and `VP64_LLVM_BIN` for 32-bit), Python 3.11+ and
VS2022 with C++ and CMake (the command-line builds use its MSVC tools too, not only the IDE project). The 32-bit
builds use the vendored VC9/SDK 6.0A headers under `third_party/vc9-runtime` (no VS2008 install).

## File Organization

- **SQL Changes**: `(1) CIV5MPDLL/DB/` - Database modifications
- **C++ Core**: `CvGameCoreDLL_Expansion2/` - Game logic
- **Lua Scripts**: `LUA/` - Mod scripts
- **UI Mods**: `UI/` - Interface modifications

## Important Notes

1. **Multiplayer Safety**: Avoid non-deterministic operations (e.g., std::map with pointer keys)
2. **Lua-UI Separation**: UI hooks must not modify game state
3. **Binary Compatibility**: Member variable order affects save game compatibility
4. **CustomMods**: Check feature flags with `gCustomMods.isFeatureName()` before using modded features