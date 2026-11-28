# Alignment Solver - Implementation Prompt

You are working on my existing **Geometry Dash 2.2081 Geode mod**, written in C++20.

Project location: `D:\projects\alignmentsolver\`

Your task is to inspect the existing project and implement a functional alignment solver. **Do not rewrite the project from scratch.** Preserve the existing architecture and coding style wherever possible.

## 1. Understand the project first

Before making changes:

- Read the official Geode documentation.
- Inspect the installed Geode SDK headers for the exact APIs and function signatures.
- Read all existing source files and understand the current implementation.
- Identify incomplete, incorrect, or missing functionality.
- Fix the `CMakeLists.txt` source glob if necessary. The current files are in the project root, not `src/`.

Do not assume APIs or hook signatures. Verify them against the installed SDK.

## 2. What the solver should do

The core idea is simple:

**I provide acceptable alignment ranges, and the bot brute-forces inputs until it finds a sequence that gets the player inside those ranges.**

For example:
- X: `64.120 - 64.121`
- Y: `30.5 - 31.0`
- Rotation: `0 - 5`
- Y velocity: `-0.1 - 0.1`

The bot should:

1. Capture the current game state.
2. Try different combinations of input actions and their timings.
3. Simulate each candidate using the actual Geometry Dash physics.
4. Evaluate the resulting player state against the supplied ranges.
5. Keep searching until it finds a valid sequence or reaches its search limits.
6. Return the exact frames and actions needed to reproduce the result.

**Do not manually implement every Geometry Dash mechanic.**

The actual game simulation should handle portals, orbs, slopes, moving objects, gravity changes, snaps, and other physics interactions. The solver should treat the game as a black box and evaluate its resulting state.

## 3. GUI

Add an accessible button to the **pause menu** that opens the solver interface.

The interface should include:

### Target ranges
- X minimum / maximum
- Y minimum / maximum
- Rotation minimum / maximum
- Y velocity minimum / maximum

Each range should be independently enabled or disabled.

### Search configuration
- Start frame
- End frame
- Evaluation frame
- Maximum number of clicks
- Allowed actions
- Search strategy
- Search limits

Supported actions should include:
- Press
- Release
- Swift
- Unswift
- Double

### Macro integration

The solver must work with the macro currently being recorded or loaded.

It should:
- Preserve existing macro inputs outside the search window.
- Search for replacement inputs inside the selected window.
- Show the resulting input sequence.
- Allow applying the result to the macro.
- Allow exporting/copying the resulting sequence.

Do not create an entirely separate macro system if the existing one can be reused.

## 4. Search implementation

Prioritize a working brute-force/search system over complicated analysis features.

The solver should:
- Generate candidate input sequences.
- Restore the starting snapshot before testing each candidate.
- Simulate the candidate using real game updates.
- Record the resulting player state.
- Calculate how far the result is from the target ranges.
- Prefer candidates that satisfy every enabled range.
- Avoid testing identical candidates repeatedly.
- Respect the configured search limits.

Use beam search or another suitable strategy if exhaustive search becomes too expensive.

A candidate is successful when **all enabled target ranges are satisfied**.

Do not make portal detection, automatic checkpoint generation, or an alignment mechanics database mandatory. The user supplies the ranges manually.

## 5. Simulation correctness

This is extremely important.

Checkpoint restoration must be reliable. Before relying on the solver, test whether restoring the same snapshot and applying the same inputs produces identical results.

Inspect whether the snapshot captures all state necessary for deterministic simulation, including:
- Player position, rotation, and velocity.
- Both players in dual mode.
- Gravity and speed state.
- Held buttons.
- Grounded and collision-related state.
- Relevant game-object and trigger state.
- Other state that can affect subsequent simulation.

Do not assume `CheckpointObject` alone restores everything.

Also verify:
- Game updates are simulated at the intended TPS.
- Input events occur on the correct frames.
- Simulation does not accidentally advance the real gameplay state.
- Deaths and effects are handled safely.
- Audio and visual effects do not spam during headless simulation.
- The original state is restored after solving.

## 6. Multiple alignment targets

Keep the architecture flexible enough to support multiple target ranges/checkpoints later.

For the initial implementation, a single target range is sufficient.

Do not overcomplicate the MVP with automatic portal tracking or mechanics classification.

## 7. Testing and build

After implementation:

1. Configure and build using the installed Geode SDK.
2. Fix all compilation and linking errors.
3. Verify that the pause-menu button opens the GUI.
4. Verify that target ranges are correctly parsed.
5. Verify deterministic snapshot restoration.
6. Verify that candidate inputs are simulated correctly.
7. Verify that successful sequences are returned with correct frame numbers.
8. Clearly distinguish what was verified through compilation/tests from what still requires in-game testing.

## Important constraints

- Work with the existing codebase.
- Do not replace working systems without a reason.
- Do not invent Geode APIs.
- Do not implement unnecessary features.
- Do not leave placeholder functions or fake solver results.
- Do not silently ignore errors.
- Keep the implementation modular and maintainable.
- Build the actual working feature, not just its GUI.

**The priority is a reliable range-based brute-force solver that finds input timings satisfying the user's alignment constraints.**