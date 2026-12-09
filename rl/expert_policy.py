"""Zero-cheat human-style heuristic expert operating strictly on the 1304-dim obs & 649-dim mask.

Used to generate clean, well-formed Behavior Cloning (BC) warm-start demonstrations
(tidy 2-column sunflower economy, saving sun for high-tier plants, Lily Pad/Flower Pot
prerequisites, lane-balanced offense, emergency instants, and Cob Cannon targeting).
"""

from __future__ import annotations

import numpy as np

from equivariant_policy import (
    GRID_C,
    GRID_CELLS,
    GRID_DIM,
    GRID_H,
    GRID_W,
    MAX_SLOTS,
    SLOT_DIM,
    SLOTS_DIM,
)

PLANT_START = 1
SHOVEL_START = 1 + MAX_SLOTS * GRID_CELLS  # 541
COB_START = SHOVEL_START + GRID_CELLS  # 595


def _decode_cost(cost_feat: float) -> float:
    return float(np.expm1(cost_feat * 3.0) * 50.0)


def _decode_sun(sun_feat: float) -> float:
    return float(np.expm1(sun_feat * 5.5) * 50.0)


def expert_select_action(
    obs: np.ndarray,
    mask: np.ndarray,
    rng: np.random.Generator | None = None,
) -> int:
    """Return a clean human-like legal action from (obs, mask)."""
    grid = obs[:GRID_DIM].reshape(GRID_C, GRID_H, GRID_W)
    slots = obs[GRID_DIM : GRID_DIM + SLOTS_DIM].reshape(MAX_SLOTS, SLOT_DIM)
    glob = obs[GRID_DIM + SLOTS_DIM :]

    active_rows = int(round(float(glob[23]) * 6.0))
    active_rows = max(1, min(GRID_H, active_rows))
    sun = _decode_sun(float(glob[0]))
    is_night = glob[11] > 0.5
    has_pool = glob[12] > 0.5
    is_roof = glob[13] > 0.5
    is_conveyor = glob[15] > 0.5

    # Grid channels reference (from PvzRlFeatures.cpp):
    # 2=grass, 3=pool, 4=roof, 5=obstacle, 6=underPlant(lily/pot),
    # 7=sunflower, 8=shooter/lobber, 9=defensive/pumpkin, 10=instant/util,
    # 13=zombie_cnt, 14=zombie_hp, 15=zombie_eating, 18=row_danger

    # 1. Fire ready Cob Cannon at highest zombie-HP 3x3 cluster
    cob_valid = np.flatnonzero(mask[COB_START : COB_START + GRID_CELLS])
    if len(cob_valid) > 0:
        best_cob_cell = -1
        best_score = -1.0
        zhp = grid[14]
        for cell in cob_valid:
            r, c = divmod(int(cell), GRID_W)
            r0, r1 = max(0, r - 1), min(active_rows, r + 2)
            c0, c1 = max(0, c - 1), min(GRID_W, c + 2)
            score = float(zhp[r0:r1, c0:c1].sum())
            if score > best_score:
                best_score = score
                best_cob_cell = int(cell)
        if best_cob_cell >= 0 and best_score > 0.25:
            return COB_START + best_cob_cell

    # Collect slot metadata
    sun_slots = []
    lily_slots = []
    pot_slots = []
    instant_slots = []
    def_slots = []
    pumpkin_slots = []
    offense_slots = []  # (priority_cost, slot_idx)
    grave_slots = []
    max_affordable_offense_cost = 0.0
    max_unaffordable_offense_cost = 0.0

    for s in range(MAX_SLOTS):
        sf = slots[s]
        if sf[0] < 0.5:
            continue
        cost = _decode_cost(float(sf[3]))
        ready_and_aff = sf[1] > 0.5
        cd_ready = sf[2] >= 0.99
        is_nocturnal = sf[19] > 0.5
        if is_nocturnal and not is_night and not is_conveyor:
            continue

        is_off = (sf[5] > 0.5) or (sf[6] > 0.5)
        if is_off:
            if ready_and_aff:
                offense_slots.append((cost, s))
                max_affordable_offense_cost = max(max_affordable_offense_cost, cost)
            elif cd_ready:
                max_unaffordable_offense_cost = max(max_unaffordable_offense_cost, cost)

        if not ready_and_aff:
            continue

        if sf[11] > 0.5:
            lily_slots.append(s)
        elif sf[12] > 0.5:
            pot_slots.append(s)
        elif sf[4] > 0.5:
            sun_slots.append((cost, s))
        elif sf[9] > 0.5:
            instant_slots.append((cost, s))
        elif sf[8] > 0.5:
            pumpkin_slots.append(s)
        elif sf[7] > 0.5:
            def_slots.append(s)
        elif sf[16] > 0.5:
            grave_slots.append(s)

    def can_plant(s: int, r: int, c: int) -> bool:
        return bool(mask[PLANT_START + s * GRID_CELLS + r * GRID_W + c])

    def plant_action(s: int, r: int, c: int) -> int:
        return PLANT_START + s * GRID_CELLS + r * GRID_W + c

    # Per-row metrics
    row_danger = [float(grid[18, r, 0]) for r in range(active_rows)]
    row_offense = [int((grid[8, r] > 0.5).sum()) for r in range(active_rows)]
    row_zombies = [float(grid[13, r].sum()) for r in range(active_rows)]
    total_sunflowers = int((grid[7, :active_rows] > 0.5).sum())
    total_offense = sum(row_offense)

    # 2. Emergency defense: zombie very close (danger > 0.52) in an under-defended lane
    urgent_rows = [r for r in range(active_rows) if row_danger[r] > 0.52 and row_zombies[r] > 0.0]
    if urgent_rows:
        r = max(urgent_rows, key=lambda rr: row_danger[rr])
        # Try instant explosive near frontmost zombie
        if instant_slots:
            z_cols = np.flatnonzero(grid[13, r] > 0.0)
            target_c = int(z_cols[0]) if len(z_cols) > 0 else 4
            for _, s in instant_slots:
                for dc in (0, -1, 1, -2):
                    cc = target_c + dc
                    if 0 <= cc < GRID_W and can_plant(s, r, cc):
                        return plant_action(s, r, cc)
        # Or place highest-DPS affordable attacker in back/mid of that row
        if offense_slots:
            offense_slots.sort(reverse=True)
            for _, s in offense_slots:
                for c in (2, 1, 3, 0, 4):
                    if can_plant(s, r, c):
                        return plant_action(s, r, c)
        # Or place defensive Wall-nut in front of zombie
        if def_slots:
            for s in def_slots:
                for c in (4, 5, 3, 2):
                    if can_plant(s, r, c):
                        return plant_action(s, r, c)

    # 3. Clean economy: plant Sunflowers / Sun-shrooms strictly in back 2 columns (col 0..1)
    target_sunflowers = 6 if is_night else (10 if has_pool else 8)
    if not is_conveyor and sun_slots and total_sunflowers < target_sunflowers:
        # Don't greed sunflowers if a zombie is threatening an empty row and we can buy an attacker
        threatened_empty = any(row_zombies[r] > 0 and row_offense[r] == 0 and row_danger[r] > 0.15 for r in range(active_rows))
        if not threatened_empty or total_sunflowers < 3:
            # Prefer Twin Sunflower upgrade when affordable, else base sunflower
            sun_slots.sort(reverse=True)
            row_order = list(range(active_rows))
            if rng is not None:
                rng.shuffle(row_order)
            for _, s in sun_slots:
                for c in (0, 1):
                    for r in row_order:
                        if can_plant(s, r, c):
                            return plant_action(s, r, c)

    # 4. Terrain prerequisites: Lily Pad on Pool (rows 2..3, cols 0..4), Flower Pot on Roof (cols 0..4)
    if has_pool and lily_slots:
        s = lily_slots[0]
        # Keep at least 2 empty lily pads ready on pool rows in cols 0..4
        empty_pads = sum(
            1
            for r in (2, 3)
            if r < active_rows
            for c in range(5)
            if grid[6, r, c] > 0.5 and grid[7, r, c] < 0.5 and grid[8, r, c] < 0.5 and grid[9, r, c] < 0.5
        )
        if empty_pads < 2:
            for c in (0, 1, 2, 3, 4):
                for r in (2, 3):
                    if r < active_rows and can_plant(s, r, c):
                        return plant_action(s, r, c)

    if is_roof and pot_slots:
        s = pot_slots[0]
        empty_pots = sum(
            1
            for r in range(active_rows)
            for c in range(5)
            if grid[6, r, c] > 0.5 and grid[7, r, c] < 0.5 and grid[8, r, c] < 0.5 and grid[9, r, c] < 0.5
        )
        if empty_pots < 3:
            for c in (0, 1, 2, 3, 4):
                for r in range(active_rows):
                    if can_plant(s, r, c):
                        return plant_action(s, r, c)

    # 5. Lane-balanced offense (save sun for high-tier attackers once baseline defense exists!)
    if offense_slots:
        offense_slots.sort(reverse=True)
        # If baseline defense is established and a much stronger attacker is off-cooldown & within reach, WAIT to save sun!
        if (
            not is_conveyor
            and total_sunflowers >= 5
            and total_offense >= active_rows
            and max_unaffordable_offense_cost >= max_affordable_offense_cost + 100.0
            and sun >= max_unaffordable_offense_cost - 125.0
            and max(row_danger) < 0.45
        ):
            return 0

        # Prioritize rows with active zombies and fewest attackers
        row_priority = sorted(
            range(active_rows),
            key=lambda r: (row_offense[r] - (2 if row_zombies[r] > 0 else 0), -row_danger[r]),
        )
        col_order = (2, 3, 1, 4, 0, 5) if not is_conveyor else (2, 3, 4, 1, 5, 0)
        for _, s in offense_slots:
            for r in row_priority:
                for c in col_order:
                    if can_plant(s, r, c):
                        return plant_action(s, r, c)

    # 6. Grave Buster on gravestones
    if grave_slots and total_offense >= 2:
        s = grave_slots[0]
        for r in range(active_rows):
            for c in range(GRID_W):
                if can_plant(s, r, c):
                    return plant_action(s, r, c)

    # 7. Defensive Wall-nut / Tall-nut / Pumpkin in mid-front columns (col 4..6) once offense exists
    if total_offense >= active_rows:
        if pumpkin_slots:
            s = pumpkin_slots[0]
            for c in (4, 3, 2, 5, 1):
                for r in range(active_rows):
                    if (grid[8, r, c] > 0.5 or grid[7, r, c] > 0.5) and can_plant(s, r, c):
                        return plant_action(s, r, c)
        if def_slots:
            s = def_slots[0]
            for r in sorted(range(active_rows), key=lambda rr: -row_danger[rr]):
                for c in (5, 6, 4):
                    if can_plant(s, r, c):
                        return plant_action(s, r, c)

    # 8. Conveyor belt: don't let belt overflow; place anything legal in reasonable columns
    if is_conveyor:
        valid = np.flatnonzero(mask[PLANT_START:SHOVEL_START])
        if len(valid) > 0:
            idx = int(rng.choice(valid)) if rng is not None else int(valid[0])
            return PLANT_START + idx

    return 0
