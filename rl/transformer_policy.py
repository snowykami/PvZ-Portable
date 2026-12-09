"""Pro GPU Policy: 6x9 Spatial Transformer + Shared Slot Cross-Attention (slot-equivariant, ~1.8M params)."""

from __future__ import annotations

import math
from typing import Any

import gymnasium as gym
import torch
import torch.nn as nn
from sb3_contrib.common.maskable.policies import MaskableActorCriticPolicy
from stable_baselines3.common.torch_layers import BaseFeaturesExtractor

from equivariant_policy import (
    GLOBAL_DIM,
    GRID_C,
    GRID_CELLS,
    GRID_DIM,
    GRID_H,
    GRID_W,
    MAX_SLOTS,
    NUM_ACTIONS,
    OBS_DIM,
    SLOT_DIM,
    SLOTS_DIM,
)

D_MODEL = 128
G_PRO_DIM = D_MODEL * 2 + GLOBAL_DIM  # 280


class SpatialTransformerPvzActor(nn.Module):
    """Global-view Spatial Transformer + Shared Slot Encoder for PvZ-Portable (6x9, 10 slots)."""

    def __init__(self, d_model: int = D_MODEL, nhead: int = 4, num_layers: int = 3) -> None:
        super().__init__()
        self.d_model = d_model
        self.scale = math.sqrt(d_model)

        self.grid_stem = nn.Sequential(
            nn.Conv2d(GRID_C, d_model, kernel_size=3, padding=1),
            nn.GELU(),
            nn.Conv2d(d_model, d_model, kernel_size=3, padding=1),
            nn.GELU(),
        )
        encoder_layer = nn.TransformerEncoderLayer(
            d_model=d_model,
            nhead=nhead,
            dim_feedforward=d_model * 2,
            dropout=0.0,
            activation="gelu",
            batch_first=True,
            norm_first=True,
        )
        self.grid_transformer = nn.TransformerEncoder(encoder_layer, num_layers=num_layers)
        self.grid_norm = nn.LayerNorm(d_model)

        # Shared slot encoder (100% permutation-equivariant across all 10 slots!)
        self.slot_encoder = nn.Sequential(
            nn.Linear(SLOT_DIM + G_PRO_DIM, d_model),
            nn.GELU(),
            nn.Linear(d_model, d_model),
            nn.GELU(),
            nn.Linear(d_model, d_model),
        )

        self.wait_head = nn.Sequential(
            nn.Linear(G_PRO_DIM, d_model),
            nn.GELU(),
            nn.Linear(d_model, 1),
        )
        nn.init.constant_(self.wait_head[-1].bias, 2.0)

        self.shovel_head = nn.Linear(G_PRO_DIM, d_model)
        self.shovel_bias = nn.Parameter(torch.tensor(-3.0, dtype=torch.float32))

        self.cob_head = nn.Linear(G_PRO_DIM, d_model)
        self.cob_bias = nn.Parameter(torch.tensor(0.0, dtype=torch.float32))

    def encode(self, obs: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        bsz = obs.shape[0]
        grid = obs[:, :GRID_DIM].reshape(bsz, GRID_C, GRID_H, GRID_W)
        slots = obs[:, GRID_DIM : GRID_DIM + SLOTS_DIM].reshape(bsz, MAX_SLOTS, SLOT_DIM)
        glob = obs[:, GRID_DIM + SLOTS_DIM :]

        h = self.grid_stem(grid)  # [B, D, 6, 9]
        tokens = h.reshape(bsz, self.d_model, GRID_CELLS).transpose(1, 2)  # [B, 54, D]
        h_cell = self.grid_norm(self.grid_transformer(tokens))  # [B, 54, D]

        pool_mean = h_cell.mean(dim=1)
        pool_max = h_cell.max(dim=1).values
        g = torch.cat([pool_mean, pool_max, glob], dim=-1)  # [B, 280]
        return h_cell, slots, g

    def forward_from_encoded(
        self, h_cell: torch.Tensor, slots: torch.Tensor, g: torch.Tensor
    ) -> torch.Tensor:
        g_exp = g.unsqueeze(1).expand(-1, MAX_SLOTS, -1)
        slot_in = torch.cat([slots, g_exp], dim=-1)
        h_slot = self.slot_encoder(slot_in)  # [B, 10, D]

        wait_logit = self.wait_head(g)  # [B, 1]
        plant_logits = torch.bmm(h_slot, h_cell.transpose(1, 2)) / self.scale  # [B, 10, 54]
        plant_logits = plant_logits.reshape(g.shape[0], MAX_SLOTS * GRID_CELLS)

        shovel_q = self.shovel_head(g).unsqueeze(-1)
        shovel_logits = torch.bmm(h_cell, shovel_q).squeeze(-1) / self.scale + self.shovel_bias

        cob_q = self.cob_head(g).unsqueeze(-1)
        cob_logits = torch.bmm(h_cell, cob_q).squeeze(-1) / self.scale + self.cob_bias

        return torch.cat([wait_logit, plant_logits, shovel_logits, cob_logits], dim=-1)

    def forward(self, obs: torch.Tensor) -> torch.Tensor:
        h_cell, slots, g = self.encode(obs)
        return self.forward_from_encoded(h_cell, slots, g)


class _IdentityObs(BaseFeaturesExtractor):
    def __init__(self, observation_space: gym.Space) -> None:
        super().__init__(observation_space, features_dim=int(observation_space.shape[0]))

    def forward(self, observations: torch.Tensor) -> torch.Tensor:
        return observations


class TransformerPvzExtractor(nn.Module):
    def __init__(self) -> None:
        super().__init__()
        self.actor_net = SpatialTransformerPvzActor()
        self.value_net_mlp = nn.Sequential(
            nn.Linear(G_PRO_DIM, 256),
            nn.GELU(),
            nn.Linear(256, 128),
            nn.GELU(),
        )
        self.latent_dim_pi = NUM_ACTIONS
        self.latent_dim_vf = 128

    def forward(self, features: torch.Tensor) -> tuple[torch.Tensor, torch.Tensor]:
        h_cell, slots, g = self.actor_net.encode(features)
        logits = self.actor_net.forward_from_encoded(h_cell, slots, g)
        v_lat = self.value_net_mlp(g)
        return logits, v_lat

    def forward_actor(self, features: torch.Tensor) -> torch.Tensor:
        return self.actor_net(features)

    def forward_critic(self, features: torch.Tensor) -> torch.Tensor:
        _, _, g = self.actor_net.encode(features)
        return self.value_net_mlp(g)


class TransformerPvzPolicy(MaskableActorCriticPolicy):
    def __init__(self, *args: Any, **kwargs: Any) -> None:
        kwargs["features_extractor_class"] = _IdentityObs
        kwargs["features_extractor_kwargs"] = {}
        kwargs["ortho_init"] = False
        super().__init__(*args, **kwargs)

    def _build_mlp_extractor(self) -> None:
        self.mlp_extractor = TransformerPvzExtractor()

    def _build(self, lr_schedule: Any) -> None:
        self._build_mlp_extractor()
        self.action_net = nn.Identity()
        self.value_net = nn.Linear(self.mlp_extractor.latent_dim_vf, 1)
        self.optimizer = self.optimizer_class(
            self.parameters(),
            lr=lr_schedule(1),
            **self.optimizer_kwargs,
        )
