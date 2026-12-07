# Voxel Game Engine: a cozy voxel life-sim, built entirely by dove

> **Animal Crossing × Stardew Valley on the surface, Terraria-style depth underneath.**
> A native **C++20 / Direct3D 11** voxel engine and game with no third-party engine, no libraries and no asset files.
> Every texture, sound and song is generated procedurally.

<p>
  <a href="https://doveide.com/"><b>🕊️ doveide.com</b></a> ·
  <a href="https://github.com/doveide/dove"><b>dove on GitHub</b></a> ·
  <a href="https://discord.com/invite/doveai"><b>Join the Discord</b></a>
</p>

**Every line of this project was written by AI agents in [dove IDE](https://doveide.com/).**
No human wrote any code, shader or asset. The whole thing came from a few plain-English prompts, starting with:

> *"Write to me a direct X11 voxel game engine with real world generation and tons of shaders. Basically minecraft but voxel with beautiful waterfalls etc."*

...and later: *"grow it into a cozy life-sim adventure."* dove planned the architecture and split the work across parallel agents, then merged their code, built it, screenshot-tested it and committed each phase.

![Village at sunset](docs/village_sunset.png)

---

## Built with dove

[**dove**](https://doveide.com/) is an IDE built around a flock of AI agents. A lead agent plans the work and hands parts of it to specialist agents running in parallel, then reviews, builds, tests and commits what they produce.
Source: [github.com/doveide/dove](https://github.com/doveide/dove). Community: [discord.com/invite/doveai](https://discord.com/invite/doveai).

| | |
|---|---|
| **Agents** | **30**: 1 lead orchestrator plus 29 specialist agents (14 on Claude Opus, 15 on Claude Sonnet), many of them running in parallel in isolated worktrees |
| **Code** | **~85,000 lines**: 227 C++ files and 25 HLSL shaders |
| **Human-written code** | **0 lines** |
| **Assets** | **0 files**: procedural textures, synthesized sound effects and procedural music |
| **Time** | About 15 hours wall-clock, from an empty folder to the last commit |
| **Phases** | Engine → rendering round 2 → foundations → core systems → life-sim → adventure → integration, each built, screenshot-verified and committed |

Every agent had a role, much like a game studio:

- **Engine:** RenderCore, MesherAgent, WorldAgent, GameAgent, RenderFX, VisualPolish
- **Atmosphere and nature:** CoreRender2, Atmosphere, Atmosphere2, Nature, LayerPolish
- **Audio and UI:** LifeSound, AudioMusic, HudAgent, UiToolkit
- **World:** SurfaceWorld, Underworld, RenderEntities, WildlifeLand, WildlifeWater
- **Cozy life:** CozyCore, VillageLife, QuestSystem, HomeDecor, FarmForage, Catching, ShopsMuseum
- **Adventure:** CombatSys, DungeonSys

The lead wrote the shared interfaces first: the game-system registry, events, entity and box rendering, the UI draw list, and the life-sim and adventure APIs. That let each agent own its own folder without collisions. Each agent then had to build cleanly and pass screenshot runs with **0 D3D11 errors** before its work was merged.

---

## Screenshots

| | |
|---|---|
| ![](docs/village_morning.png) **Village morning.** Volumetric clouds, god rays, procedural biomes | ![](docs/village_winter.png) **Winter.** Seasons repaint the world with snow cover and frost |
| ![](docs/wildlife_lake.png) **Wildlife.** Land, sky and water creatures with daily routines | ![](docs/village_npcs.png) **Villagers.** Schedules, dialogue, gifts and friendship hearts |
| ![](docs/layer_crystal.png) **Crystal Caverns** | ![](docs/layer_magma.png) **Magma Depths** |
| ![](docs/layer_dream.png) **The Dream.** Waterfalls that flow upward | ![](docs/layer_sky.png) **Sky Islands** |
| ![](docs/boss_prism_warden.png) **Boss: the Prism Warden.** Multi-phase fight with telegraphed attacks | ![](docs/boss_jungle.png) **Lost Jungle boss arena** |
| ![](docs/combat_swing.png) **Combat.** Combos, crits, hit-stop and sparks | ![](docs/combat_night.png) **Night monsters.** Every attack is telegraphed and dodgeable |
| ![](docs/dungeon_mirrors.png) **Dungeon puzzle.** Mirrors with a traced light beam | ![](docs/home_interior.png) **Your home.** Furniture and upgrades |
| ![](docs/fishing.png) **Fishing** | ![](docs/museum.png) **Museum** |
| ![](docs/quest_board.png) **Quest board** | ![](docs/village_sunset.png) **Golden hour** |

---

## Features

### Rendering (Direct3D 11, all hand-rolled HLSL)
- Cascaded **shadow maps**, **SSAO**, **bloom**, **auto-exposure**, filmic **tonemapping**, **FXAA**
- **Volumetric clouds**, **volumetric light**, **god rays**, **lens flare**, rainbows and lightning bolts
- **Water**: animated surface, caustics from a height map, foam, and **waterfalls** with mist
- **Weather**: rain, snow, puddles and wet surfaces; seasons with snow cover and frost
- Foliage wind animation, emissive glow mushrooms and crystals, pooled GPU particles
- A full **day/night cycle**, with a sky and fog mood for each layer

### World
- Procedural terrain streamed and meshed in chunks on worker threads, with face and frustum culling
- **Eight surface biomes**: forest, jungle, snow, cherry, desert, beach/ocean, meadow and swamp, each with its own palette, plants, ambience, particles and wildlife
- **Six depths**: Surface, Caves, Crystal, Lost Jungle, Magma and Dream, plus **Sky Islands**
- Landmarks, villages and dungeons placed by the world generator

### Living world
- Wildlife on land, in the sky and in the water, with routines; some can be fed or befriended
- Ambient particles for each biome that react to wind and to the player
- Seasons, weather and a calendar

### Cozy life
- **Villages** whose NPCs keep schedules, talk, take gifts and build friendship
- **Shops**: general store, blacksmith, tailor, fishmonger and café, plus a **museum** to donate to
- **Farming**, **foraging**, **fishing**, **bug catching**, **mining**, **cooking** and **crafting**
- A **home** with furniture placement and upgrades, and a **collections log**
- **Quests**: task boards, NPC requests and a main questline

### Adventure
- Fair, cozy-first **combat**: a 3-hit sword combo, a charged bow, dodge rolls with i-frames, and hit-stop
- **17 monster species** across the layers; every attack is telegraphed with a wind-up pose, a glow and a ground decal
- **Dungeons** with five trap kinds, five puzzle kinds, chests and keys
- **Six multi-phase bosses** with arenas, boss bars, minions and relic rewards
- **Gear**: armour and charms, made at the forge
- **Fainting** sends you home rather than ending the game

### Systems
- Save/load, procedural audio with positional sound cues, and procedural music for each biome and layer
- 17 pluggable game systems and 560 items, all registered at startup

---

## Building

Requirements: Windows 10/11, Visual Studio 2022 (MSVC with C++20), CMake 3.20+.

```bash
cmake -S . -B build
cmake --build build --config RelWithDebInfo
build/RelWithDebInfo/VoxelEngine.exe
```

Useful flags: `--seed N`, `--dim 0-5` (start in a layer), `--time 0..1`, `--season 0-3`, `--load <slot>`, `--novsync`.

## Controls

| Key | Action |
|---|---|
| WASD, Space, Shift/Ctrl | Move, jump, sprint |
| Double-tap a direction | Dodge roll |
| LMB | Use the held tool or attack |
| RMB | Talk, interact or place |
| 1–9, mouse wheel | Hotbar |
| E | Inventory |
| M / J / C | Map, quest journal, collections |
| G | Gear |
| T | Cycle the tracked quest |
| R | Rotate furniture |
| Esc | Pause and settings |

## Debug showcase modes

Set one of these environment variables to jump straight to a feature:

- `VOXEL_VILLAGE_DEMO=1`, `VOXEL_FARM_DEMO=1`, `VOXEL_CATCH_DEMO=fish|bugs`, `VOXEL_HOME_DEMO=1`
- `VOXEL_SHOP_DEMO=museum|cafe|blacksmith`, `VOXEL_QUEST_DEMO=1`
- `VOXEL_COMBAT_DEMO=1|telegraph|swing`, `VOXEL_DUNGEON_DEMO=boss|traps|puzzle:mirrors`
- `VOXEL_STATS=120` prints performance stats.

Performance: about **140 fps** on average at the village with vsync off (RelWithDebInfo), and a steady 60 fps with vsync on.

---

*Made with [dove IDE](https://doveide.com/): an IDE where a lead agent plans, delegates to a flock of agents, reviews their work and ships it.*

**[Get dove](https://doveide.com/)** · **[Star dove on GitHub](https://github.com/doveide/dove)** · **[Join the Discord](https://discord.com/invite/doveai)**
