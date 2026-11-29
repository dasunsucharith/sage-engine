# 0003 — Integrated server: single-player runs as server + client

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M1 onwards (structure), M8 (real networking)

## Context

Shardfall ships single-player first, but must be able to grow into co-op multiplayer. Retrofitting multiplayer onto a game where the UI, rendering and gameplay all edit the same world directly usually means a rewrite.

## Decision

Even in single-player, the game is split into two halves that talk only through messages:

```text
          commands (inputs)                     ┌───────────────────────┐
┌────────┐ ──────────────────────────────────>  │  Simulation ("server") │
│ Client │                                      │  authoritative world,  │
│ render │ <──────────────────────────────────  │  blocks, creatures,    │
│ UI     │   snapshots + events (state changes) │  physics, game rules   │
│ audio  │                                      └───────────────────────┘
└────────┘
       single-player: an in-memory loopback channel (no sockets, no lag)
       multiplayer (later): the same messages over the network
```

* **Simulation (server)** owns the truth: chunks, entities, inventories, game rules. It runs on SAGE's fixed 60 Hz clock; block updates (crops, fluids, resonance) run at 20 Hz.
* **Client** owns presentation: rendering, UI, sound, camera, input, and *predicting* the local player's movement so controls feel instant.
* **Clients never change the world directly.** "Break block at (x, y, z)" is a *command*. The simulation validates it (in range? the right tool?), applies it, and sends the result back as an *event*.
* **One serialization format** for chunks and entity state, used by both saves ([ADR 0006](0006-voxel-collision-and-region-saves.md)) and the network.
* **Lua follows the FiveM convention SAGE already uses:** a resource's `manifest.json` lists `server_scripts`, `client_scripts` and `shared_scripts`. Server scripts run in the simulation's Lua state; client scripts run in the client's. In single-player both run in one process but in **separate Lua states**, so a script can't accidentally rely on the other side's variables.
* Existing `scripts` entries keep working (treated as client + server combined) so current SAGE games are unaffected.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Single-player only now, multiplayer "later" | Practically means a rewrite later. |
| Full networking now | Extra work that doesn't help the first release; the split alone is enough to stay ready. |
| Lockstep (all players simulate everything) | Fragile with large voxel worlds and many creatures; one desync breaks the session. |

## Consequences

* **Good:** multiplayer later is mostly "replace the loopback with a socket"; cheating is harder (the server validates); bugs are easier to find because state changes are explicit messages that can be logged and replayed.
* **Costs / risks:** more boilerplate for each gameplay feature (a command + an event); some latency-hiding code (client prediction) is needed from the start for the player.
* **How we'll know it works:** headless tests that run the simulation **without a client**, and a "network simulation" debug mode that adds artificial delay to the loopback channel, so we see problems in single-player long before real multiplayer exists.
