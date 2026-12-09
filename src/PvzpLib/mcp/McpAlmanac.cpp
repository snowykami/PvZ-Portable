/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../../LawnApp.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/Zombie.h"

namespace pvzp::mcp
{

namespace
{
constexpr const char* kGuideCountersMarkdown = R"MD(# PvZ Tactical Counter Matrix & Hard Rules

## 1. Special Zombie Counter Matrix
Always check `level_zombies` in `pvz_observe` during the Seed Chooser phase before picking seeds.

| Zombie | Engine HP (Body + Armor) | Core Threat | Best Counters | Common Pitfalls |
| :--- | :--- | :--- | :--- | :--- |
| **Balloon Zombie** (`balloon_zombie`) | 270 + balloon | Flies over all ground/lobbed plants; triggers mower if unpopped | **Blover** (global instant clear), **Cattail** (homing anti-air), **Cactus** (single lane) | Straight shooters, pults, and Gloom-shrooms CANNOT hit flying balloons |
| **Digger Zombie** (`digger_zombie`) | 270 + 100 helm | Tunnels to col 0, pops up behind backline and eats rightward | **Magnet-shroom** (steals pickaxe underground!), **Gloom-shroom** at col 1-2 (3x3 AoE kills behind), **Split Pea**, **Starfruit**, **Cattail** | Do NOT rely on front-facing peashooters; protect col 0-1 sun/cannons |
| **Zomboni** (`zomboni`) | 1350 | Crushes plants, lays ice trail (`ice_trails`) that blocks planting & spawns Bobsleds | **Spikerock** (survives 9 crushes), **Spikeweed** (1-shot), **Squash**, **Jalapeno** (also melts entire row's ice!), **Cherry Bomb**, **Cob Cannon** | Cannot be chilled/frozen by Snow Pea/Winter Melon; ice blocks planting until melted or expired |
| **Bungee Zombie** (`bungee_zombie`) | 450 | Drops from sky in Roof / Endless waves to steal plants or drop zombies | **Umbrella Leaf** (protects its 3x3 area), **Ice-shroom** (freezes them during drop so firepower kills them) | One Umbrella Leaf covers 3x3; place strategically to shield Cob Cannons & Winter Melons |
| **Jack-in-the-Box Zombie** (`jack_in_the_box_zombie`) | 500 | Randomly explodes in a 3x3 radius, destroying key defenses | **Magnet-shroom** (steals box), **Winter Melon / Ice-shroom** (slows walk & buys kill time), **Cob Cannon / Doom-shroom / Cherry Bomb** (burst before reaching col 6) | Never let Jack reach your front wall/Gloom columns unchilled |
| **Pogo Zombie** (`pogo_zombie`) | 500 | Bounces rapidly over Wall-nuts and normal plants | **Magnet-shroom** (steals pogo stick), **Tall-nut** (blocks jump!), **Split Pea / Squash / Winter Melon** | Normal Wall-nut does NOT stop Pogo |
| **Ladder Zombie** (`ladder_zombie`) | 500 + 500 shield | Fast, blocks straight shots with ladder, places ladder on Wall-nut/Tall-nut/Pumpkin | **Magnet-shroom** (steals ladder), **Fume-shroom / Gloom-shroom** (pierces shield), **Pults** (lob over shield) | Straight peas waste 500 dmg on the ladder shield |
| **Screen Door Zombie** (`screen_door_zombie`) | 270 + 1100 shield | Blocks straight shots with 1100 HP door | **Fume-shroom / Gloom-shroom** (pierces door directly to 270 body!), **Cabbage/Kernel/Melon-pult** (lobs over door), **Magnet-shroom** | Snow Pea chill is blocked by the door; Winter Melon splash & Fume-shroom bypass it |
| **Buckethead / Football** (`buckethead_zombie`, `football_zombie`) | 270+1100 / 270+1400 | High armor tank; Football moves fast | **Magnet-shroom** (strips 1100/1400 helm instantly!), **Potato Mine / Squash / Chomper** (early), **Winter Melon / Cob Cannon** (late) | Don't overspend early; 25-sun Potato Mine or 50-sun Squash handles early tanks cheaply |
| **Pole Vaulter / Dolphin Rider** (`pole_vaulting_zombie`, `dolphin_rider_zombie`) | 500 | Vaults over the first plant encountered | **Tall-nut** (blocks vault), cheap bait plant (Puff-shroom / Lily Pad) to waste jump, **Tangle Kelp** (water) | Never place valuable attackers in the frontmost unprotected cell |
| **Dancing Zombie** (`dancing_zombie`) | 500 | Summons 4 Backup Dancers around itself | **Hypno-shroom** (turns summons against zombies), **Squash / Cherry Bomb / Gloom-shroom / Winter Melon** | Kill before it advances deep into col 5-6 |
| **Snorkel Zombie** (`snorkel_zombie`) | 270 | Submerged in pool; immune to straight shots until surfacing to eat | **Cabbage/Kernel/Melon-pult**, **Cattail**, **Tangle Kelp**, **Wall-nut/Lily Pad** (forces surface), **Gloom-shroom** | Peashooters/Repeaters cannot hit submerged Snorkels |
| **Catapult Zombie** (`catapult_zombie`) | 850 | Parks at col 8 and lobs basketballs at your **leftmost** plant in the row | **Umbrella Leaf** (blocks basketballs in 3x3), **Spikerock / Spikeweed** (if it advances), **Cob Cannon / Cherry Bomb / Jalapeno / Squash** | Protects backline sun/cannons with Umbrella Leaf or burst Catapult fast |
| **Gargantuar / Giga-Gargantuar** (`gargantuar`, `redeyed_gargantuar`) | 3000 / 6000 | Smashes plants in 1 hit; throws Imp to ~col 2-3 at 50% HP | **2x instant kills** for Garg (4x for Giga): **Cob Cannon (1800 dmg)**, **Doom-shroom / Cherry Bomb / Jalapeno / Squash (1800 dmg)**, **Winter Melon** (slows smash), **Spikerock** (takes 9 smashes to stall!), **Puff-shroom / Pumpkin** fodder | Always keep Pumpkin + Gloom-shroom or Cattail ready to clean up thrown Imps at col 2-3 |

## 2. Hard Engine Rules (Never Violate)
1. **Nocturnal Mushrooms**: `puff_shroom`, `sun_shroom`, `fume_shroom`, `hypno_shroom`, `scaredy_shroom`, `ice_shroom`, `doom_shroom`, `sea_shroom`, `magnet_shroom`, `gloom_shroom` **sleep during Day/Pool/Roof** — you MUST bring `coffee_bean` (`instant_coffee`) to wake them!
2. **Aquatic Tiles**: Pool/Fog rows `2` and `3` are water. Non-aquatic plants require `lily_pad` first.
3. **Roof Tiles**: All Roof tiles require `flower_pot` first. **Cols 0..4 are sloped**, blocking straight-line shooters (`peashooter`, `repeater`, `snow_pea`, `gatling_pea`, `cactus`) from hitting zombies on the right — use **Pults** (`cabbage_pult`, `kernel_pult`, `melon_pult`, `winter_melon`)!
4. **Upgrade (Purple) Cards**: You MUST bring the base plant too:
   - `twin_sunflower` -> `sunflower` | `gatling_pea` -> `repeater` | `gloom_shroom` -> `fume_shroom`
   - `cattail` -> `lily_pad` | `winter_melon` -> `melon_pult` | `gold_magnet` -> `magnet_shroom`
   - `spikerock` -> `spikeweed` | `cob_cannon` -> 2 horizontally adjacent `kernel_pult`s (occupies `(row, col)` and `(row, col+1)`).
5. **Survival / Endless Sun Inflation**: Each existing copy of a purple upgrade plant adds **+50 sun** to the cost of the next copy of that same upgrade.
6. **Custom Rule — Cob Cannon Pumpkin Armor**: Unlike vanilla PvZ, **this build allows planting 1 or 2 `pumpkin`s on a `cob_cannon`** (on its left tile `(row, col)`, right tile `(row, col+1)`, or both; existing Pumpkins on Kernel-pults are also preserved on upgrade). Wearing 1 Pumpkin gives **4000 HP** chewing protection across the entire 2-tile Cob Cannon; wearing 2 Pumpkins gives **8000 HP relay protection** (when one side breaks, the surviving Pumpkin automatically takes over protecting the whole Cob Cannon against all chewing from either side, including Imps and Diggers; Gargantuar smashes / Zombonis still crush as usual). Fully compatible with `auto_repair_pumpkin` in `pvz_set_reflexes`.
7. **Custom Rule — 7 Rare In-Field Fusion Plants (Tiered Sun Inflation)**: Plant the **Catalyst** card directly onto an unfused **Base** plant on the lawn via `pvz_place_plant` (full heal on upgrade; Wall-nut First Aid preserves fusion on `solar_nut` and `cherry_pumpkin`; shoveling suppresses deathrattles):
   - **`magma_spikerock` (`jalapeno` onto `spikerock`)** — Cost `125 + 75/copy`: 9 crushes, 60 dmg/cycle (vs 40), auto-melts row ice trails, and on 9th crush death triggers full-row Jalapeno burn (1800 dmg).
   - **`frost_cannon` (`ice_shroom` onto `cob_cannon`, wakes immediately)** — Cost `150 + 100/copy`: 38s reload (`3325` ticks); missile deals 1200 dmg in 3x3 + 4.5s deep freeze & 12s chill in wide 5x3 (200px) and extinguishes Boss fireballs.
   - **`storm_shroom` (`magnet_shroom` onto `gloom_shroom`)** — Cost `150 + 75/copy`: 3x3 piercing 80/volley + `+40` bonus shock dmg/volley vs pool/chilled/frozen zombies; every 6s fires 3x3 EMP stripping metal from up to 2 zombies (priority: Jack > Digger > Ladder > Pogo > Bucket/Football/Door).
   - **`solar_nut` (`sunflower` onto `tall_nut`)** — Cost `100 + 50/copy`: 8000 HP; passive 25 sun/36s + reactive 25 sun per 500 HP lost + bursts up to 150 sun when squished by Gargantuar/Zomboni.
   - **`cherry_pumpkin` (`cherry_bomb` onto `pumpkin`, including on Cob Cannons!)** — Cost `150 + 75/copy`: 4000 HP; detonates 3x3 Cherry Bomb (1800 dmg) when chewed to 0 HP OR when crushed by Gargantuar/Zomboni — and on crush sacrifices ONLY the Cherry Pumpkin so the **inner plant (including Cob Cannon) survives**!
   - **`prismatic_cattail` (`repeater` onto `cattail`)** — Cost `200 + 125/copy`: fires **4 homing spikes per volley** (vs 2) that **bypass shields** (Screen Door/Ladder/Newspaper) AND **pierce 1 extra zombie (2 hits/spike)**, each rolling a random Prismatic Buff: Frost (35%: chill + 12% 1.5s freeze), Butter (20%: stun), Inferno (25%: +20 direct + 15 splash in 70px), Lucky Coin (20%: +10 dmg + Silver/5% Gold coin).
   - **`jianshouqing_shroom` (`puff_shroom` onto `hypno_shroom`, wakes immediately)** — Cost `100 + 50/copy`: when eaten, mind-controls the zombie AND summons **4 mind-controlled Imps** in a Dancer-style cross around it; while the poisoned zombie lives, it hallucinates **+2 more mind-controlled Imps every 7s** (up to 2 extra waves, 8 Imps total); if squished by Gargantuar/Zomboni, bursts 2 mind-controlled Imps.
)MD";

constexpr const char* kGuideFormationsMarkdown = R"MD(# PvZ Stage Checklists & Proven Formation Blueprints

Grid convention: `row` is 0-based top-to-bottom (`0..4` on 5-row maps, `0..5` on Pool/Fog where rows `2,3` are water); `col` is 0-based left-to-right (`0..8`, zombies enter from `col 8`).

## 1. Stage-by-Stage Mandatory Deck Checklist
- **Day (5 rows)**: `sunflower`, `potato_mine` (25 sun early stall!), main DPS (`repeater` / `melon_pult` / `winter_melon`), chill (`snow_pea` or `winter_melon`), `wall_nut` or `pumpkin`, instant (`squash`, `cherry_bomb`, `jalapeno`).
- **Night (5 rows)**: `sun_shroom` (cheaper & faster than Sunflower in night), **`puff_shroom` (0 sun — spam aggressively on cols 2-5!)**, `fume_shroom` (pierces Screen Door & hits AoE), `grave_buster` (if graves exist), `ice_shroom` / `doom_shroom`, `magnet_shroom` (if Bucket/Football/Door/Ladder).
- **Pool (6 rows, water = r2, r3)**: **`lily_pad` mandatory**, `tangle_kelp` (25 sun water instant-kill), `cattail` (global homing + anti-air), `winter_melon` / `gloom_shroom` + `coffee_bean` (if using mushrooms), `spikeweed`/`spikerock` + `jalapeno` if `zomboni` in `level_zombies`.
- **Fog (6 rows, water = r2, r3)**: `sun_shroom`, `puff_shroom`, `sea_shroom`, `lily_pad`, **`plantern` or `blover`** (Blover also clears `balloon_zombie`!), `split_pea`/`magnet_shroom`/`gloom_shroom` if `digger_zombie` in `level_zombies`, `cattail`.
- **Roof (5 rows, slope = c0..c4)**: **`flower_pot` mandatory**, **Pults only for backline** (`cabbage_pult`, `kernel_pult`, `melon_pult`, `winter_melon`), **`umbrella_leaf` mandatory** if `bungee_zombie` or `catapult_zombie` in `level_zombies` (place at `r1,c1` and `r3,c1`, plus `r1,c5`/`r3,c5` if needed).

## 2. Opening Economy Tempo (Universal Rule)
1. **Waves 1-2**: Prioritize economy! Aim for **at least 1 full column (5-6) of Sunflowers/Sun-shrooms** (2 columns = 8-12 in longer/Hard/Endless levels).
2. **Stall the first 2-3 zombies cheaply**: Use `potato_mine` (25 sun, arm at col 2-3 ~14s early), `squash` (50 sun), or `puff_shroom` (0 sun) instead of rushing expensive attackers — this snowballs your sun economy dramatically.
3. **Never let an unblocked zombie pass col 3 without an answer**: Use `pvz_advance` with `stop_on: {"zombie_spawned": true, "zombie_crossed_col": 6, "sun_at_least": 50, "wave_changed": true}` and `auto_collect: true`.

## 3. Proven Adventure Universal Formation (5-Row Day/Night/Roof)
```
Col:   0     1     2     3     4     5     6     7     8
r0:   SUN   SUN   WML   DPS   DPS   NUT    .     .     .
r1:   SUN   UMB   WML   DPS   DPS   NUT    .     .     .
r2:   SUN   SUN   WML   DPS   DPS   NUT    .     .     .
r3:   SUN   UMB   WML   DPS   DPS   NUT    .     .     .
r4:   SUN   SUN   WML   DPS   DPS   NUT    .     .     .
```
- `c0-c1`: Sunflowers / Twin Sunflowers (on Roof/Catapult/Bungee levels, put `umbrella_leaf` at `(1,1)` and `(3,1)` — covers `r0..r4, c0..c2`!).
- `c2`: `winter_melon` (one at `r1` and `r3` chills ALL 5 rows via 3x3 splash!) or `snow_pea` / `melon_pult`.
- `c3-c4`: Main DPS (`repeater`+`torchwood`, `fume_shroom`, or `melon_pult`).
- `c5`: `wall_nut` / `tall_nut` (optional `spikerock` at `c6-c7` against Zomboni/Gargantuar).

## 4. Proven Survival Pool Endless Formation A: Classic 8-Cob (`经典八炮`)
Best overall Survival Endless meta — clears Giga-Gargantuars, Zombonis, Jacks, and Bungees reliably past 100+ flags.
```
Col:   0      1      2      3      4      5      6      7      8
r0:  [WML]  [GLM]  [TSU]  [TSU]  [WML]  [GLM]  [SRK]  [SRK]   .
r1:  [WML]  [UMB]  [COB======]   [COB======]   [SRK]  [SRK]   .
r2:  [COB======]   [COB======]   [COB======]   [GLM]  [GLM]   .   <-- Water (Lily Pad)
r3:  [COB======]   [COB======]   [COB======]   [GLM]  [GLM]   .   <-- Water (Lily Pad)
r4:  [WML]  [UMB]  [COB======]   [COB======]   [SRK]  [SRK]   .
r5:  [WML]  [GLM]  [TSU]  [TSU]  [WML]  [GLM]  [SRK]  [SRK]   .
```
*(Brackets `[...]` = protected by `pumpkin`; `COB======` = 2-col Cob Cannon; `GLM` at `(0,1)/(5,1)` kills Diggers & thrown Imps; `GLM` at `(2,6)/(2,7)/(3,6)/(3,7)` shreds Pool + adjacent land lanes `r1, r4`; `UMB` at `(1,1)/(4,1)` blocks Bungees & Catapults.)*
- **Cob Cannon Pumpkin Armor (Custom Rule)**: You CAN plant 1 or 2 `pumpkin`s onto any `cob_cannon` (`(row, col)` and/or `(row, col+1)`) for 4000 / 8000 HP shared relay anti-chew protection against Imps, Diggers, and frontline walkers (still guard against Gargantuar smashes & Zombonis with `spikerock` / blasts).
- **Cob Firing Cadence**: Fire Cobs in pairs (one aimed at `r1, c7-8` and one at `r4, c7-8` — 3x3 splash hits `r0..r2` and `r3..r5`!). With 8 Cobs (34.75s reload each), you have 4 full-screen pairs ready every ~8.7s!
- **Pool Ambush (Final/Flag waves)**: Keep `ice_shroom` + `coffee_bean` ready to freeze/cancel pool-rising zombies, or blast `r2/r3, c6-7` with a Cob pair.

## 5. Proven Survival Pool Endless Formation B: Cobless Winter-Melon + Gloom (`无炮冰瓜忧郁菇`)
Simpler for AI to build and manage (zero Cob micro, very stable for early-to-mid Endless and Survival Hard):
```
Col:   0      1      2      3      4      5      6      7      8
r0:  [TSU]  [GLM]  [WML]  [WML]  [GLM]  [TNT]  [SRK]   .      .
r1:  [TSU]  [UMB]  [WML]  [WML]  [WML]  [TNT]  [SRK]   .      .
r2:  [TSU]  [CAT]  [WML]  [WML]  [GLM]  [GLM]  [GLM]  [TNT]   .   <-- Water
r3:  [TSU]  [CAT]  [WML]  [WML]  [GLM]  [GLM]  [GLM]  [TNT]   .   <-- Water
r4:  [TSU]  [UMB]  [WML]  [WML]  [WML]  [TNT]  [SRK]   .      .
r5:  [TSU]  [GLM]  [WML]  [WML]  [GLM]  [TNT]  [SRK]   .      .
```
- Bring `pumpkin` + `imitater:pumpkin` (repair frontline Pumpkins), `cherry_bomb`, `jalapeno`, `squash`, `ice_shroom` + `coffee_bean` (or `doom_shroom`) to burst Giga-Gargantuars and Zombonis.
- `CAT` (Cattail) at `(2,1)` & `(3,1)` automatically handles all Balloon Zombies and stray Imps across all 6 rows.
- **Rare Fusion Upgrades (Custom Rules)**: Upgrade frontline `spikerock` -> `magma_spikerock` (`jalapeno`), key `gloom_shroom` -> `storm_shroom` (`magnet_shroom`), `cattail` -> `prismatic_cattail` (`repeater`, 4-shot buff spikes!), 1-2 `cob_cannon` -> `frost_cannon` (`ice_shroom`, 5x3 freeze), `tall_nut` -> `solar_nut` (`sunflower`), `hypno_shroom` -> `jianshouqing_shroom` (`puff_shroom`, wakes immediately + summons 4+2+2 hallucination mind-controlled Imps!), and key `pumpkin` (even on Cob Cannons!) -> `cherry_pumpkin` (`cherry_bomb`, anti-crush sacrifice + 3x3 1800 blast).
)MD";

struct ZombieAlmanacMeta
{
	ZombieType type;
	int bodyHp;
	int helmHp;
	int shieldHp;
	const char* threat;
	const char* counters;
};

const ZombieAlmanacMeta* FindZombieMeta(ZombieType t)
{
	static constexpr ZombieAlmanacMeta kTable[] = {
		{ZombieType::ZOMBIE_NORMAL,           270,    0,    0, "low",      "Any attacker / Puff-shroom"},
		{ZombieType::ZOMBIE_FLAG,             270,    0,    0, "low",      "Leads huge waves; any AoE"},
		{ZombieType::ZOMBIE_TRAFFIC_CONE,     270,  370,    0, "low",      "Potato Mine (early), Snow Pea, Repeater, Fume-shroom"},
		{ZombieType::ZOMBIE_POLEVAULTER,      500,    0,    0, "medium",   "Tall-nut (blocks jump), bait with Puff-shroom/Wall-nut, Squash"},
		{ZombieType::ZOMBIE_PAIL,             270, 1100,    0, "medium",   "Magnet-shroom (strips bucket), Potato Mine, Squash, Winter Melon"},
		{ZombieType::ZOMBIE_NEWSPAPER,        270,    0,  150, "medium",   "Fume-shroom/Pults bypass paper; Snow Pea slows rage"},
		{ZombieType::ZOMBIE_DOOR,             270,    0, 1100, "medium",   "Fume-shroom/Gloom-shroom (pierces door), Pults (lob over), Magnet-shroom"},
		{ZombieType::ZOMBIE_FOOTBALL,         270, 1400,    0, "high",     "Magnet-shroom (strips 1400 helm), Squash, Winter Melon, Cob Cannon"},
		{ZombieType::ZOMBIE_DANCER,           500,    0,    0, "high",     "Hypno-shroom, Squash, Cherry Bomb, Gloom-shroom, Winter Melon"},
		{ZombieType::ZOMBIE_BACKUP_DANCER,    270,    0,    0, "low",      "Splash/AoE (Fume-shroom, Gloom-shroom, Melon-pult)"},
		{ZombieType::ZOMBIE_DUCKY_TUBE,       270,    0,    0, "low",      "Water variant of normal/cone/bucket; Cattail, Tangle Kelp, pool DPS"},
		{ZombieType::ZOMBIE_SNORKEL,          270,    0,    0, "medium",   "Pults, Cattail, Tangle Kelp, Gloom-shroom, Lily Pad bait"},
		{ZombieType::ZOMBIE_ZAMBONI,         1350,    0,    0, "critical", "Spikerock, Spikeweed, Squash, Jalapeno (melts ice), Cherry Bomb, Cob Cannon"},
		{ZombieType::ZOMBIE_BOBSLED,          270,  300,    0, "medium",   "Prevent Zomboni ice; Jalapeno, Cherry Bomb, Gloom-shroom, Winter Melon"},
		{ZombieType::ZOMBIE_DOLPHIN_RIDER,    500,    0,    0, "high",     "Tall-nut on Lily Pad, Tangle Kelp, bait Lily Pad, Gloom-shroom"},
		{ZombieType::ZOMBIE_JACK_IN_THE_BOX,  500,    0,    0, "critical", "Magnet-shroom (steals box), Winter Melon chill, Cob Cannon/Doom/Cherry"},
		{ZombieType::ZOMBIE_BALLOON,          270,    0,    0, "critical", "Blover (global instant), Cattail (homing), Cactus"},
		{ZombieType::ZOMBIE_DIGGER,           270,  100,    0, "critical", "Magnet-shroom (steals pickaxe underground), Gloom-shroom at col 1, Split Pea, Starfruit, Cattail"},
		{ZombieType::ZOMBIE_POGO,             500,    0,    0, "high",     "Magnet-shroom (steals pogo), Tall-nut (blocks), Squash, Winter Melon"},
		{ZombieType::ZOMBIE_YETI,            1350,    0,    0, "low",      "Bonus drops; freeze with Ice-shroom/Winter Melon + burst"},
		{ZombieType::ZOMBIE_BUNGEE,           450,    0,    0, "critical", "Umbrella Leaf (protects 3x3), Ice-shroom (freezes during grab)"},
		{ZombieType::ZOMBIE_LADDER,           500,    0,  500, "high",     "Magnet-shroom, Fume-shroom/Gloom-shroom, Pults, Squash"},
		{ZombieType::ZOMBIE_CATAPULT,         850,    0,    0, "high",     "Umbrella Leaf (shields backline 3x3), Cob Cannon, Cherry Bomb, Jalapeno, Squash"},
		{ZombieType::ZOMBIE_GARGANTUAR,      3000,    0,    0, "critical", "2x instants (Cob/Doom/Cherry/Jalapeno/Squash) + Winter Melon + Spikerock stall; protect col 2-3 from Imp"},
		{ZombieType::ZOMBIE_IMP,              270,    0,    0, "medium",   "Backline Gloom-shroom, Cattail, Pumpkin on col 1-3"},
		{ZombieType::ZOMBIE_BOSS,           40000,    0,    0, "boss",     "Ice-shroom cancels fireball; Jalapeno cancels iceball; save instants for head drops"},
		{ZombieType::ZOMBIE_REDEYE_GARGANTUAR,6000,   0,    0, "critical", "4x instants (Cob pairs + Doom/Cherry/Jalapeno) + Winter Melon + Spikerock + Pumpkin"}
	};
	for (const auto& entry : kTable)
		if (entry.type == t) return &entry;
	return nullptr;
}

const char* PlantTacticalRole(SeedType t)
{
	switch (t)
	{
	case SeedType::SEED_PEASHOOTER:     return "Basic single-lane shooter (20 dmg/shot).";
	case SeedType::SEED_SUNFLOWER:      return "Primary daytime sun producer (+25 sun/24s). Plant 1-2 full columns early.";
	case SeedType::SEED_CHERRYBOMB:     return "Instant 3x3 explosion (1800 dmg). Kills all normal/armored zombies; 2x kills Gargantuar.";
	case SeedType::SEED_WALLNUT:        return "4000 HP defensive wall. Stalls zombies; vaulted by Pole/Pogo/Dolphin.";
	case SeedType::SEED_POTATOMINE:     return "25 sun early-game killer (1800 dmg, 14s arm time). Best cheap answer to Wave 1-3 zombies.";
	case SeedType::SEED_SNOWPEA:        return "Single-lane pea + chill (50% slow). Chill blocked by Screen Door/Ladder; fire removes chill.";
	case SeedType::SEED_CHOMPER:        return "Instant-eats 1 zombie (42s chew). Cannot eat Gargantuar/Zomboni/Catapult.";
	case SeedType::SEED_REPEATER:       return "Fires 2 peas/volley; base plant for Gatling Pea; pairs with Torchwood.";
	case SeedType::SEED_PUFFSHROOM:     return "0 sun short-range night shooter. Spam at Night/Fog; cheap Gargantuar smash fodder.";
	case SeedType::SEED_SUNSHROOM:      return "25 sun nocturnal producer (+15 small, +25 after 120s). Best Night/Fog economy.";
	case SeedType::SEED_FUMESHROOM:     return "Piercing 4-tile AoE; bypasses Screen Door & Ladder shields. Base for Gloom-shroom.";
	case SeedType::SEED_GRAVEBUSTER:    return "Removes gravestones at Night (prevents final-wave grave spawns).";
	case SeedType::SEED_HYPNOSHROOM:    return "Turns eating zombie into ally (great vs Football / Dancing Zombie).";
	case SeedType::SEED_SCAREDYSHROOM:  return "25 sun long-range night shooter; hides when zombie is within 1 tile.";
	case SeedType::SEED_ICESHROOM:      return "Global freeze (4s) + chill (15s). Stops Bungee/pool ambush/Zomboss fireballs.";
	case SeedType::SEED_DOOMSHROOM:     return "Massive 5x5 explosion (1800 dmg), leaves temporary crater (180s).";
	case SeedType::SEED_LILYPAD:        return "Required base for non-aquatic plants on Pool/Fog water rows (r2, r3). Base for Cattail.";
	case SeedType::SEED_SQUASH:         return "50 sun instant smash (1800 dmg). Cheap killer for Zomboni, Football, Pole, Gargantuar.";
	case SeedType::SEED_THREEPEATER:    return "Fires peas in 3 adjacent lanes; strong with Torchwood in Pool/Day.";
	case SeedType::SEED_TANGLEKELP:     return "25 sun water instant-kill (1 target). Great for Snorkel & Dolphin Rider.";
	case SeedType::SEED_JALAPENO:       return "Full-row fire (1800 dmg) + melts Zomboni ice trail + cancels Zomboss iceball.";
	case SeedType::SEED_SPIKEWEED:      return "Ground damage; 1-shots Zomboni/Catapult (destroyed in process). Base for Spikerock.";
	case SeedType::SEED_TORCHWOOD:      return "Doubles pea damage to fire peas + tiny splash, BUT cancels Snow Pea/Winter Melon chill.";
	case SeedType::SEED_TALLNUT:        return "8000 HP tall wall. Blocks Pole Vaulter, Dolphin Rider, and Pogo jumps!";
	case SeedType::SEED_SEASHROOM:      return "0 sun aquatic Puff-shroom for Fog early water defense.";
	case SeedType::SEED_PLANTERN:       return "Clears fog in a large radius around itself.";
	case SeedType::SEED_CACTUS:         return "Pops Balloon Zombies in its lane (usually outclassed by Blover/Cattail).";
	case SeedType::SEED_BLOVER:         return "Instantly blows away ALL Balloon Zombies on screen and temporarily clears Fog.";
	case SeedType::SEED_SPLITPEA:       return "Shoots 1 pea forward + 2 backward; counters Digger Zombie.";
	case SeedType::SEED_STARFRUIT:      return "5-way star shooter; great in clusters against Diggers and multi-lane waves.";
	case SeedType::SEED_PUMPKINSHELL:   return "4000 HP protective shell planted OVER another plant (including Cob Cannon in this build: 1-2 Pumpkins share 4000/8000 HP relay anti-chew protection across both Cob tiles). Core Endless defense.";
	case SeedType::SEED_MAGNETSHROOM:   return "Steals metal from Bucket, Football, Screen Door, Ladder, Pogo, Jack-in-the-Box, and underground Digger!";
	case SeedType::SEED_CABBAGEPULT:    return "Roof lobbed attacker (40 dmg, slower); bypasses Roof slope & Screen Door.";
	case SeedType::SEED_FLOWERPOT:      return "Required base for planting on Roof tiles.";
	case SeedType::SEED_KERNELPULT:     return "Lobbed attacker; 25% chance to stun zombie with butter. 2 adjacent = Cob Cannon base.";
	case SeedType::SEED_INSTANT_COFFEE: return "Wakes one sleeping nocturnal mushroom on Day/Pool/Roof.";
	case SeedType::SEED_GARLIC:         return "Diverts biting zombies to adjacent lane (enables Gloom-shroom kill-corridors).";
	case SeedType::SEED_UMBRELLA:       return "Protects 3x3 area from Bungee Zombies and Catapult basketballs!";
	case SeedType::SEED_MARIGOLD:       return "Produces coins (not combat).";
	case SeedType::SEED_MELONPULT:      return "Heavy lobbed AoE (80 direct + 26 splash in 3x3). Base for Winter Melon.";
	case SeedType::SEED_GATLINGPEA:     return "Upgrade on Repeater: 4 peas/volley. Very high single-lane DPS with Torchwood.";
	case SeedType::SEED_TWINSUNFLOWER:  return "Upgrade on Sunflower: +50 sun/24s. Essential for Endless economy.";
	case SeedType::SEED_GLOOMSHROOM:    return "Upgrade on Fume-shroom: rapid 3x3 piercing AoE (80 dmg/cycle, 4x20). Top Endless DPS & anti-Digger/Imp.";
	case SeedType::SEED_CATTAIL:        return "Upgrade on Lily Pad: global homing spikes across all lanes + pops Balloon Zombies.";
	case SeedType::SEED_WINTERMELON:    return "Upgrade on Melon-pult: heavy 3x3 AoE + chills all hit zombies (50% slow). S-tier crowd control.";
	case SeedType::SEED_GOLD_MAGNET:    return "Upgrade on Magnet-shroom: auto-collects coins/diamonds (loses metal-stealing!).";
	case SeedType::SEED_SPIKEROCK:      return "Upgrade on Spikeweed: 2x damage; survives 9 Zomboni crushes or Gargantuar smashes!";
	case SeedType::SEED_COBCANNON:      return "Upgrade on 2 horizontal Kernel-pults: manual 3x3 nuke (1800 dmg, 34.75s reload). Custom rule: CAN wear 1-2 Pumpkins on left/right tiles for shared 4000/8000 HP relay chew protection!";
	case SeedType::SEED_IMITATER:       return "Duplicates any non-upgrade plant with an independent cooldown (select as 'imitater:<seed>').";
	default:                            return "";
	}
}

} // namespace

const char* GetGuideCountersMarkdown() { return kGuideCountersMarkdown; }
const char* GetGuideFormationsMarkdown() { return kGuideFormationsMarkdown; }

json BuildPlantAlmanacEntry(SeedType st, Board* board)
{
	const PlantDefinition& def = GetPlantDefinition(st);
	json item = {
		{"id", static_cast<int>(st)},
		{"seed", SeedCanonicalName(st)},
		{"short_code", SeedShortCode(st)},
		{"base_cost", def.mSeedCost},
		{"refresh_sec", def.mRefreshTime / 100.0},
		{"nocturnal", Plant::IsNocturnal(st)},
		{"aquatic", Plant::IsAquatic(st)},
		{"is_upgrade", Plant::IsUpgrade(st)},
		{"layer", PlantLayerName(st)},
		{"role", PlantTacticalRole(st)}
	};
	if (board)
		item["current_cost"] = board->GetCurrentPlantCost(st, SeedType::SEED_NONE);
	std::string prereq = PlantUpgradePrerequisite(st);
	if (!prereq.empty())
		item["upgrade_on"] = prereq;
	return item;
}

json BuildZombieAlmanacEntry(ZombieType zt)
{
	const ZombieDefinition& def = GetZombieDefinition(zt);
	json item = {
		{"id", static_cast<int>(zt)},
		{"type", ZombieCanonicalName(zt)},
		{"value", def.mZombieValue},
		{"starting_level", def.mStartingLevel}
	};
	if (const ZombieAlmanacMeta* meta = FindZombieMeta(zt))
	{
		item["body_hp"] = meta->bodyHp;
		item["helm_hp"] = meta->helmHp;
		item["shield_hp"] = meta->shieldHp;
		item["total_hp"] = meta->bodyHp + meta->helmHp + meta->shieldHp;
		item["threat"] = meta->threat;
		item["counters"] = meta->counters;
	}
	return item;
}

json BuildAlmanacJson(Board* board, const std::string& category, const std::string& query)
{
	if (!query.empty())
	{
		SeedType st = ParseSeedType(json(query));
		ZombieType zt = ParseZombieType(json(query));
		json res = {{"query", query}};
		if (st != SeedType::SEED_NONE && st < NUM_SEEDS_IN_CHOOSER)
			res["plant"] = BuildPlantAlmanacEntry(st, board);
		if (zt != ZombieType::ZOMBIE_INVALID)
			res["zombie"] = BuildZombieAlmanacEntry(zt);
		if (!res.contains("plant") && !res.contains("zombie"))
			res["error"] = "No plant or zombie matched '" + query + "'";
		return res;
	}

	std::string cat = NormalizeKey(category);
	if (cat == "counters")
		return {{"category", "counters"}, {"guide_markdown", kGuideCountersMarkdown}};
	if (cat == "formations")
		return {{"category", "formations"}, {"guide_markdown", kGuideFormationsMarkdown}};

	if (cat == "plants")
	{
		json arr = json::array();
		for (int i = 0; i < NUM_SEEDS_IN_CHOOSER; ++i)
			arr.push_back(BuildPlantAlmanacEntry(static_cast<SeedType>(i), board));
		return {{"category", "plants"}, {"count", arr.size()}, {"plants", std::move(arr)}};
	}
	if (cat == "zombies")
	{
		json arr = json::array();
		for (int i = 0; i < NUM_ZOMBIE_TYPES; ++i)
		{
			ZombieType zt = static_cast<ZombieType>(i);
			if (zt >= ZombieType::ZOMBIE_PEA_HEAD && zt <= ZombieType::ZOMBIE_TALLNUT_HEAD) continue;
			arr.push_back(BuildZombieAlmanacEntry(zt));
		}
		return {{"category", "zombies"}, {"count", arr.size()}, {"zombies", std::move(arr)}};
	}

	// Default "summary" (or "level_counters"): focused briefing for current level's allowed zombies if on a board!
	json res = {
		{"category", "summary"},
		{"available_categories", json::array({"summary", "plants", "zombies", "counters", "formations"})},
		{"available_resources", json::array({"pvz://guide/counters", "pvz://guide/formations"})}
	};
	if (board)
	{
		json levelBrief = json::array();
		for (int i = 0; i < NUM_ZOMBIE_TYPES; ++i)
		{
			if (!board->mZombieAllowed[i]) continue;
			levelBrief.push_back(BuildZombieAlmanacEntry(static_cast<ZombieType>(i)));
		}
		res["stage"] = LawnApp::GetStageString(board->mLevel);
		res["background"] = BackgroundName(board->mBackground);
		res["level_zombie_counters"] = std::move(levelBrief);
	}
	return res;
}


} // namespace pvzp::mcp

#endif // PVZP_ENABLE_MCP
