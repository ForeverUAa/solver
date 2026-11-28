# Alignment Solver — Project Structure

**Alignment Solver** (`yourname.alignment-solver`, `v0.1.0`) is a C++20 [Geode](https://geode-sdk.org/) mod for **Geometry Dash** (Windows `2.2081`, Geode `5.8.2`). It searches for timed input sequences (hold, release, swift click, unswift, double click) within a relative frame window that land the player inside target X, Y, rotation, and Y-velocity ranges at a chosen evaluation frame.

---

## Directory Layout

```text
d:\projects\alignmentsolver\
├── CMakeLists.txt          # CMake build definition (C++20, Geode SDK integration)
├── mod.json                # Geode mod manifest and settings schema
├── main.cpp                # Geode $modify hooks (PlayLayer, GJBaseGameLayer, FMODAudioEngine)
├── AlignmentSolver.hpp     # Core solver types, config/status structs, AlignmentSolver API
├── AlignmentSolver.cpp     # Search engine (Beam / Exhaustive), physics stepping, autoplay, export
├── StateSnapshot.hpp       # Savestate wrapper declaration
├── StateSnapshot.cpp       # CheckpointObject + exact player/progress capture & restore
├── SolverOverlay.hpp       # In-game UI overlay class declaration
├── SolverOverlay.cpp       # In-game UI overlay layout, controls, and time-sliced tick loop
└── build-msvc\             # CMake/Ninja MSVC build output (deps, bindings, .dll, .geode)
```

> **Note:** `CMakeLists.txt` currently declares `file(GLOB SOURCES CONFIGURE_DEPENDS src/*.cpp)`, while the `.cpp` and `.hpp` source files sit in the repository root.

---

## Build & Mod Configuration

### `CMakeLists.txt`
- Requires CMake `3.21+`, sets `CMAKE_CXX_STANDARD 20` (`REQUIRED ON`), `CMAKE_OSX_ARCHITECTURES "arm64;x86_64"`, and `CMAKE_CXX_VISIBILITY_PRESET hidden`.
- Defines shared library target `AlignmentSolver`, requires the `GEODE_SDK` environment variable, adds `$ENV{GEODE_SDK}`, and invokes `setup_geode_mod(${PROJECT_NAME})`.

### `mod.json`
- **Mod ID / Name / Version:** `yourname.alignment-solver` / `Alignment Solver` / `v0.1.0`
- **Target:** Geode `5.8.2`, Geometry Dash Windows `2.2081`
- **Tags:** `utility`, `editor`, `developer`
- **Settings:**
  - `tps` (`int`): Physics TPS, default `240`, range `60`–`960` (must match the physics TPS used by the game/macro).

---

## Modules & Responsibilities

### 1. Game Hooks (`main.cpp`)
Uses Geode's `$modify` macro to integrate the solver and UI into Geometry Dash:

- **`AlignPlayLayer` (`PlayLayer`)**
  - `init`: Adds an `"Align"` button in the top-right corner (`z = 9999`) that calls `SolverOverlay::toggle()`.
  - `update(float dt)`: Freezes the live world when `AlignmentSolver::frozen()` is true and `isStepping()` is false; allows headless steps driven by the solver.
  - `destroyPlayer(PlayerObject*, GameObject*)`: When `isStepping()` is true, suppresses normal death effects/resets and flags death via `AlignmentSolver::markDead()`.
  - `onQuit()`: Calls `AlignmentSolver::clear()` so retained `CheckpointObject` references are released before leaving the level.
- **`AlignGJBGL` (`GJBaseGameLayer`)**
  - `processCommands(float dt)`: When `this` is the active `PlayLayer`, invokes `AlignmentSolver::autoPlayInject(pl)` to inject solved inputs during live playback.
- **`AlignAudio` (`FMODAudioEngine`)**
  - `playEffect(...)`: Suppresses sound effects (`return 0`) while `AlignmentSolver::isStepping()` is true.

---

### 2. Core Search Engine (`AlignmentSolver.hpp`, `AlignmentSolver.cpp`)
Everything lives in `namespace align`:

- **Target & Scoring Types**
  - `Range`: Optional `[lo, hi]` interval (`enabled`, `excess(v)`, `scale()`).
  - `Target`: Holds `x`, `y`, `rot`, `yvel` (`Range`s) and `usePlayer2`. `distance(PlayerObject*)` sums `std::log1p(excess / scale)` across enabled ranges (with `wrapDeg` handling for rotation); returns `0.0` when inside every enabled range.
- **Actions & Search Configuration**
  - `ActionType`: `None`, `Press`, `Release`, `Swift`, `Unswift`, `Double`.
  - `TimedAction`: `{ int frame; ActionType type; }` (frame relative to the start snapshot).
  - `Strategy`: `Beam` or `Exhaustive`.
  - `SolverConfig`: Input window (`windowStart`, `windowEnd`), `evalFrame`, `maxClicks` (press-down budget), `tps`, `beamWidth`, `maxNodes`, action toggles (`allowSwift`, `allowUnswift`, `allowDouble`), and `strategy`.
  - `SolverStatus`: Tracks `running`, `solved`, `iterations`, `best` distance, `elapsedSec`, current `frame`, and status `message`.
- **`AlignmentSolver` (Singleton)**
  - **Setup & Lifecycle:** `setStart`, `begin`, `tick(pl, budgetMs)`, `stop`, `clear`.
  - **Headless Simulation:**
    - `plan(...)`: Maps an `ActionType` and current `held` state to ordered button events for a single physics step.
    - `step(...)`: Queues button events on button `1`, sets `m_stepping = true`, calls `pl->update(dt)` (up to 8 times until `m_gameState.m_currentProgress` advances), and checks `!m_died`.
    - `project(...)`: Coasts with no inputs until `evalFrame` and computes `m_target.distance(p)`.
  - **Search (`expand`, `advanceFrame`):** Expands each node in `m_beam` across allowed actions within `maxClicks`, snapshots immediately after the step, projects to `evalFrame` to score, returns on `d <= 0.0`, and prunes `m_next` to `beamWidth` (`Beam`) or `maxNodes` (`Exhaustive`).
  - **Playback & Export:** `buildPlayback()`, `startAutoPlay()`, `autoPlayInject()` (injects queued button events once per relative step during live play), `describe()` (human-readable action list), and `macroText()` (`<absolute step> 1 <down|up>`).

---

### 3. State Savestates (`StateSnapshot.hpp`, `StateSnapshot.cpp`)
- **`align::StateSnapshot`**
  - Wraps a `geode::Ref<CheckpointObject>` created via `pl->createCheckpoint()` (not added to `m_checkpointArray`) to restore level objects, triggers, portals, and groups via `pl->loadFromCheckpoint(...)`.
  - Stores and re-applies exact simulation state on top of the checkpoint: `m_gameState.m_currentProgress`, `m_isDualMode`, and per-player `PlayerState` (`pos`, `rot`, `yVel`, `speed`, `flipped`, `onGround`, `held` from `m_holdingButtons[1]`).

---

### 4. In-Game Overlay UI (`SolverOverlay.hpp`, `SolverOverlay.cpp`)
- **`SolverOverlay` (`cocos2d::CCLayerColor`)**
  - Singleton-managed modal overlay (`g_overlay`) attached to the running scene at `z = 10000` with touch priority `-600` (swallows touches) and freezes `PlayLayer` while open.
  - **Inputs (`geode::TextInput`):**
    - Window start / end / eval frame (`0`, `30`, `60`)
    - Max clicks / beam width / ± capture tolerance (`2`, `64`, `0.01`)
    - Target `min` / `max` pairs for `X`, `Y`, `Rot`, and `Y-vel`
  - **Toggles (`CCMenuItemToggler`):** `Swift`, `Unswift`, `Double`, `Exhaustive (BFS)`.
  - **Buttons:** `Set Start`, `Capture` (populates target ranges from `m_player1` ± tolerance), `Solve`, `Stop`, `Copy` (writes `macroText()` to clipboard), `Play` (starts autoplay and closes overlay), `Close`.
  - **Time-Sliced Execution:** `update(float)` calls `AlignmentSolver::tick(PlayLayer::get(), 6.0)` (6 ms per frame) and updates `m_status` and `m_result` labels.

---

## Runtime Flow

```text
[PlayLayer "Align" button]
        │
        ▼
SolverOverlay::toggle() ──► Freezes PlayLayer (m_frozen = true)
        │
        ├─► "Set Start" ──► StateSnapshot::capture(pl)
        ├─► "Capture"   ──► Fills X/Y/Rot/Y-vel min/max from m_player1 ± tol
        ├─► "Solve"     ──► AlignmentSolver::begin()
        │                       │
        │                       ▼ (6 ms/frame via SolverOverlay::update)
        │                   AlignmentSolver::tick() ─► expand() ─► step() + project()
        │                       │
        │                       ├─► Solved (distance <= 0.0) ─► buildPlayback()
        │                       └─► Restores m_start on finish/stop
        ├─► "Copy"      ──► Copies macroText() to system clipboard
        └─► "Play"      ──► startAutoPlay() + closes overlay ─► AlignGJBGL::processCommands injects inputs
```
