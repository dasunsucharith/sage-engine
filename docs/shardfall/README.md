# Shardfall (working title)

Shardfall is the flagship game being built on SAGE: a block-building survival adventure with small beveled blocks, an endless world, six story regions with boss fights, and a world that visibly heals as you play.

The game and the engine are developed **together, in public**: every milestone adds a generic, documented engine system *and* the game content that proves it works. If you want to build your own voxel game on SAGE, the engine half of every milestone is yours to reuse.

| Document | What it covers |
| :--- | :--- |
| [Game Design Document](game-design.md) | Story, world, blocks, survival, creatures, bosses, modes, menus and settings |
| [Roadmap](../roadmap.md) | Milestones M1 to M8: engine features, game features, docs, tests and performance targets |
| [Architecture Decision Records](../adr/README.md) | *Why* each technical choice was made (block size, world layout, multiplayer-ready design, UI library, lighting, collision and saves, settings) |

**Status:** Milestone 1 (voxel core) is playable: `sage.exe --shardfall`. Walk, fly and break/place beveled blocks in an endless generated world with a voxel hero, first-person arm and material sounds. Milestone 2 (menus and settings) is next.
