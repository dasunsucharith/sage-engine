# 0005 — Flood-fill voxel light combined with real-time PBR lighting

* **Status:** Accepted
* **Date:** 2026-11-29
* **Milestone:** M3

## Context

SAGE already has strong real-time lighting: PBR, cascaded sun shadows, SSAO, bloom and up to 16 nearest point lights (with clustered culling). A voxel world adds two needs that these don't cover:
1. **Caves and interiors must be dark** even where the sun shadow maps don't reach (shadow cascades end at ~255 m and don't cover deep underground).
2. **Hundreds of torches, lanterns and crystals** per area, far more than 16 real-time lights.

## Decision

* Each block stores two **light levels (0–15)**, computed by flood fill (breadth-first spreading, dropping 1 per block):
  * **Sky light:** how open to the sky a block is. Used to fade the sun, sky ambient and fog into darkness underground.
  * **Block light:** light from emitting blocks (torches, lava, shard crystals), with an **RGB tint** per emitter so crystals glow in their colour.
* Light levels are baked into the chunk vertices when the chunk is meshed ([ADR 0001](0001-small-beveled-voxels.md)) and updated incrementally when blocks change (only the affected area is re-flooded and re-meshed).
* The voxel shader combines them with the existing pipeline: `sun (shadowed) × sky light` + `sky ambient × sky light × AO` + `block light colour`.
* The **nearest few light-emitting blocks** (for example lanterns close to the player) are also promoted to SAGE's real-time point lights, so they cast proper specular highlights on wet or metallic surfaces up close.
* Day/night only changes a single "sky brightness" uniform; no relighting needed when the sun moves.

## Alternatives considered

| Option | Why not |
| :--- | :--- |
| Only real-time lights | 16 lights can't cover a lit cave or a village at night. |
| Real-time global illumination (DDGI, voxel cone tracing) | Desirable later (it's on the long-term engine roadmap), but too expensive and complex for the first release on mid-range hardware. |
| Light stored per chunk instead of per block | Too coarse; light would leak through walls. |

## Consequences

* **Good:** dark caves, many cheap lights, coloured crystal glow, no cost per frame for static light.
* **Costs / risks:** light updates when blocks change must be fast (budget: under 1 ms for a typical torch placement, on a worker thread) and correct across chunk borders.
* **How we'll know it works:** unit tests for flood fill (light spreads and is removed correctly, including across chunk borders); a benchmark for worst-case updates (breaking a cave ceiling); screenshots of a lit cave and of a chunk border with no visible seam.
