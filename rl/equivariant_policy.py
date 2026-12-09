"""Permutation- & translation-equivariant MaskablePPO policy for PvZ-Portable (6x9, 10 slots)."""

from __future__ import annotations

from typing import Any

import gymnasium as gym
import numpy as np
import torch
import torch.nn as nn
from sb3_contrib.common.maskable.policies import MaskableActorCriticPolicy
from stable_baselines3.common.torch_layers import BaseFeaturesExtractor

GRID_C = 20
GRID_H = 6
GRID_W = 9
GRID_CELLS = GRID_H * GRID_W  # 54
GRID_DIM = GRID_C * GRID_CELLS  # 1080
MAX_SLOTS = 10
SLOT_DIM = 20
SLOTS_DIM = MAX_SLOTS * SLOT_DIM  # 200
GLOBAL_DIM = 24
OBS_DIM = GRID_DIM + SLOTS_DIM + GLOBAL_DIM  # 1304
NUM_ACTIONS = 1 + MAX_SLOTS * GRID_CELLS + GRID_CELLS + GRID_CELLS  # 649
HIDDEN_DIM = 64
G_DIM = HIDDEN_DIM * 2 + GLOBAL_DIM  # 152


class EquivariantPvzActorNet(nn.Module):
    """Pure actor module (obs -> 649 action logits) exported to ONNX and PVZR v2 binary."""

    def __init__(self) -> None:
        super().__init__()
        self.conv1 = nn.Conv2d(GRID_C, 32, kernel_size=3, padding=1)
        self.conv2 = nn.Conv2d(32, HIDDEN_DIM, kernel_size=3, padding=1)
        self.slot_fc1 = nn.Linear(SLOT_DIM + G_DIM, HIDDEN_DIM)
        self.slot_fc2 = nn.Linear(HIDDEN_DIM, HIDDEN_DIM)
        self.wait_head = nn.Linear(G_DIM, 1)
        self.shovel_head = nn.Linear(G_DIM, HIDDEN_DIM)
        self.shovel_bias = nn.Parameter(torch.tensor(-3.0, dtype=torch.float32))
        self.cob_head = nn.Linear(G_DIM, HIDDEN_DIM)
        self.cob_bias = nn.Parameter(torch.tensor(0.0, dtype=torch.float32))

        # Initialize Wait bias positive so initial P(Wait) ~ 0.35 instead of 1/649
        nn.init.constant_(self.wait_head.bias, 2.5)

    def encode(self, obs: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        bsz = obs.shape[0]
        grid = obs[:, :GRID_DIM].reshape(bsz, GRID_C, GRID_H, GRID_W)
        slots = obs[:, GRID_DIM : GRID_DIM + SLOTS_DIM].reshape(bsz, MAX_SLOTS, SLOT_DIM)
        glob = obs[:, GRID_DIM + SLOTS_DIM :]

        h = torch.relu(self.conv1(grid))
        h = torch.relu(self.conv2(h))  # [B, 64, 6, 9]
        h_cell = h.reshape(bsz, HIDDEN_DIM, GRID_CELLS).transpose(1, 2)  # [B, 54, 64]

        pool_mean = h_cell.mean(dim=1)  # [B, 64]
        pool_max = h_cell.max(dim=1).values  # [B, 64]
        g = torch.cat([pool_mean, pool_max, glob], dim=-1)  # [B, 152]
        return h_cell, slots, g

    def forward_from_encoded(
        self, h_cell: torch.Tensor, slots: torch.Tensor, g: torch.Tensor
    ) -> torch.Tensor:
        g_exp = g.unsqueeze(1).expand(-1, MAX_SLOTS, -1)  # [B, 10, 152]
        slot_in = torch.cat([slots, g_exp], dim=-1)  # [B, 10, 172]
        h_slot = self.slot_fc2(torch.relu(self.slot_fc1(slot_in)))  # [B, 10, 64]

        wait_logit = self.wait_head(g)  # [B, 1]
        plant_logits = torch.bmm(h_slot, h_cell.transpose(1, 2)) / 8.0  # [B, 10, 54]
        plant_logits = plant_logits.reshape(g.shape[0], MAX_SLOTS * GRID_CELLS)  # [B, 540]

        shovel_q = self.shovel_head(g).unsqueeze(-1)  # [B, 64, 1]
        shovel_logits = torch.bmm(h_cell, shovel_q).squeeze(-1) / 8.0 + self.shovel_bias  # [B, 54]

        cob_q = self.cob_head(g).unsqueeze(-1)  # [B, 64, 1]
        cob_logits = torch.bmm(h_cell, cob_q).squeeze(-1) / 8.0 + self.cob_bias  # [B, 54]

        return torch.cat([wait_logit, plant_logits, shovel_logits, cob_logits], dim=-1)

    def forward(self, obs: torch.Tensor) -> torch.Tensor:
        h_cell, slots, g = self.encode(obs)
        return self.forward_from_encoded(h_cell, slots, g)


class IdentityObsExtractor(BaseFeaturesExtractor):
    """Pass raw flat obs straight through to EquivariantPvzPolicy."""

    def __init__(self, observation_space: gym.Space) -> None:
        super().__init__(observation_space, features_dim=int(observation_space.shape[0]))

    def forward(self, observations: torch.Tensor) -> torch.Tensor:
        return observations


class EquivariantPvzMlpExtractor(nn.Module):
    """SB3-compatible extractor returning (action_logits [B, 649], value_latent [B, 64])."""

    def __init__(self) -> None:
        super().__init__()
        self.actor_net = EquivariantPvzActorNet()
        self.value_fc1 = nn.Linear(G_DIM, 128)
        self.value_fc2 = nn.Linear(128, 64)
        self.latent_dim_pi = NUM_ACTIONS
        self.latent_dim_vf = 64

    def forward(self, features: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
        h_cell, slots, g = self.actor_net.encode(features)
        logits = self.actor_net.forward_from_encoded(h_cell, slots, g)
        v_lat = torch.relu(self.value_fc2(torch.relu(self.value_fc1(g))))
        return logits, v_lat

    def forward_actor(self, features: torch.Tensor) -> torch.Tensor:
        return self.actor_net(features)

    def forward_critic(self, features: torch.Tensor) -> torch.Tensor:
        _, _, g = self.actor_net.encode(features)
        return torch.relu(self.value_fc2(torch.relu(self.value_fc1(g))))


class EquivariantPvzPolicy(MaskableActorCriticPolicy):
    """MaskableActorCriticPolicy using our equivariant Conv+Slot-Dot architecture."""

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        kwargs["features_extractor_class"] = IdentityObsExtractor
        kwargs["features_extractor_kwargs"] = {}
        kwargs["ortho_init"] = False
        super().__init__(*args, **kwargs)

    def _build_mlp_extractor(self) -> None:
        self.mlp_extractor = EquivariantPvzMlpExtractor()

    def _build(self, lr_schedule: Any) -> None:
        self._build_mlp_extractor()
        # action_net is Identity because mlp_extractor.forward_actor already outputs 649 logits!
        self.action_net = nn.Identity()
        self.value_net = nn.Linear(self.mlp_extractor.latent_dim_vf, 1)
        self.optimizer = self.optimizer_class(
            self.parameters(),
            lr=lr_schedule(1),
            **self.optimizer_kwargs,
        )
