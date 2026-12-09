"""Gymnasium wrapper around the native C++ pvz_rl headless simulation."""

from __future__ import annotations

import os
from typing import Any

import gymnasium as gym
import numpy as np

import pvz_rl


DEFAULT_RES_DIR = os.path.expanduser(
    "~/Applications/PvZ Portable.app/Contents/Resources"
)


class PvzGymEnv(gym.Env):
    """Single-process Gymnasium environment for PvZ-Portable."""

    metadata = {"render_modes": []}

    def __init__(
        self,
        res_dir: str = DEFAULT_RES_DIR,
        save_dir: str = "/tmp/pvz_rl_worker_0",
        level: int = 4,
        frame_skip: int = 50,
        max_steps: int = 800,
    ) -> None:
        super().__init__()
        self.res_dir = res_dir
        self.save_dir = save_dir
        self.level = level
        self.frame_skip = frame_skip
        self.max_steps = max_steps

        self._sim = pvz_rl.PvzRlEnv(
            res_dir=res_dir,
            save_dir=save_dir,
            level=level,
            frame_skip=frame_skip,
            max_steps=max_steps,
        )
        self._obs_dim = int(self._sim.obs_dim)
        self._num_actions = int(self._sim.num_actions)

        self.observation_space = gym.spaces.Box(
            low=-1.0,
            high=10.0,
            shape=(self._obs_dim,),
            dtype=np.float32,
        )
        self.action_space = gym.spaces.Discrete(self._num_actions)
        self._last_mask = np.zeros(self._num_actions, dtype=bool)
        self._last_mask[0] = True
        self._ep_reward = 0.0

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
        lvl = int(options["level"]) if options and "level" in options else self.level
        obs, mask, info = self._sim.reset(level=lvl, seed=sim_seed)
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
                "reward": self._ep_reward,
                "won": bool(info_dict.get("won", False)),
                "lost": bool(info_dict.get("lost", False)),
                "steps": int(info_dict.get("steps", 0)),
                "kills": int(info_dict.get("kills", 0)),
                "damage": float(info_dict.get("damage", 0.0)),
                "plants_placed": int(info_dict.get("plants_placed", 0)),
                "sunflowers_placed": int(info_dict.get("sunflowers_placed", 0)),
                "mowers_lost": int(info_dict.get("mowers_lost", 0)),
            }
        return (
            np.asarray(obs, dtype=np.float32),
            r,
            bool(terminated),
            bool(truncated),
            info_dict,
        )
