"""Multi-mode Gymnasium wrapper for PvZ-Portable Universal 6x9 TD training."""

from __future__ import annotations

import os
from typing import Any

import gymnasium as gym
import numpy as np

import pvz_rl
from equivariant_policy import NUM_ACTIONS, OBS_DIM

DEFAULT_RES_DIR = os.path.expanduser(
    "~/Applications/PvZ Portable.app/Contents/Resources"
)


class PvzUniversalEnv(gym.Env):
    """Samples (game_mode, level, max_steps) from a configurable curriculum task pool."""

    metadata = {"render_modes": []}

    def __init__(
        self,
        res_dir: str = DEFAULT_RES_DIR,
        save_dir: str = "/tmp/pvz_rl_u_0",
        task_pool: list[tuple[int, int, int]] | None = None,
        task_weights: list[float] | None = None,
        randomize_deck: bool = True,
        unlock_all: bool = True,
        frame_skip: int = 50,
    ) -> None:
        super().__init__()
        self.res_dir = res_dir
        self.save_dir = save_dir
        self.task_pool = task_pool or [(0, 4, 900)]
        self.task_weights = self._norm_weights(task_weights, len(self.task_pool))
        self.randomize_deck = randomize_deck
        self.unlock_all = unlock_all
        self.frame_skip = frame_skip

        self._sim = pvz_rl.PvzRlEnv(
            res_dir=res_dir,
            save_dir=save_dir,
            frame_skip=frame_skip,
            max_steps=1500,
        )
        self.observation_space = gym.spaces.Box(
            low=-2.0,
            high=10.0,
            shape=(OBS_DIM,),
            dtype=np.float32,
        )
        self.action_space = gym.spaces.Discrete(NUM_ACTIONS)
        self._last_mask = np.zeros(NUM_ACTIONS, dtype=bool)
        self._last_mask[0] = True
        self._ep_reward = 0.0

    @staticmethod
    def _norm_weights(weights: list[float] | None, n: int) -> np.ndarray:
        if weights is None or len(weights) != n:
            return np.ones(n, dtype=np.float64) / max(1, n)
        arr = np.asarray(weights, dtype=np.float64)
        s = arr.sum()
        return arr / s if s > 0 else np.ones(n, dtype=np.float64) / max(1, n)

    def set_task_pool(
        self,
        task_pool: list[tuple[int, int, int]],
        task_weights: list[float] | None = None,
    ) -> None:
        self.task_pool = list(task_pool)
        self.task_weights = self._norm_weights(task_weights, len(self.task_pool))

    def action_masks(self) -> np.ndarray:
        return self._last_mask

    def reset(
        self,
        *,
        seed: int | None = None,
        options: dict[str, Any] | None = None,
    ) -> tuple[np.ndarray, dict[str, Any]]:
        super().reset(seed=seed)
        sim_seed = int(seed) if seed is not None else int(self.np_random.integers(0, 2**31 - 1))

        if options and "game_mode" in options:
            gm = int(options["game_mode"])
            lvl = int(options.get("level", 1))
            max_s = int(options.get("max_steps", 1200))
        else:
            idx = int(self.np_random.choice(len(self.task_pool), p=self.task_weights))
            gm, lvl, max_s = self.task_pool[idx]

        obs, mask, info = self._sim.reset(
            game_mode=gm,
            level=lvl,
            seed=sim_seed,
            randomize_deck=self.randomize_deck,
            unlock_all=self.unlock_all,
            max_steps=max_s,
        )
        self._last_mask = np.asarray(mask, dtype=bool)
        self._ep_reward = 0.0
        return np.asarray(obs, dtype=np.float32), dict(info)

    def step(
        self, action: int
    ) -> tuple[np.ndarray, float, bool, bool, dict[str, Any]]:
        obs, reward, terminated, truncated, mask, info = self._sim.step(int(action))
        self._last_mask = np.asarray(mask, dtype=bool)
        r = float(reward)
        self._ep_reward += r
        info_dict = dict(info)
        if terminated or truncated:
            info_dict["episode_summary"] = {
                "game_mode": int(info_dict.get("game_mode", 0)),
                "level": int(info_dict.get("level", 0)),
                "reward": self._ep_reward,
                "won": bool(info_dict.get("won", False)),
                "lost": bool(info_dict.get("lost", False)),
                "truncated": bool(info_dict.get("truncated", False)),
                "steps": int(info_dict.get("steps", 0)),
                "kills": int(info_dict.get("kills", 0)),
                "plants_placed": int(info_dict.get("plants_placed", 0)),
                "sunflowers_placed": int(info_dict.get("sunflowers_placed", 0)),
                "shovels_used": int(info_dict.get("shovels_used", 0)),
                "cobs_fired": int(info_dict.get("cobs_fired", 0)),
                "mowers_lost": int(info_dict.get("mowers_lost", 0)),
                "survival_stages_cleared": int(info_dict.get("survival_stages_cleared", 0)),
                "flags": int(info_dict.get("flags", 0)),
            }
        return (
            np.asarray(obs, dtype=np.float32),
            r,
            bool(terminated),
            bool(truncated),
            info_dict,
        )
