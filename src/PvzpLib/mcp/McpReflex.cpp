/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../../GameConstants.h"
#include "../../LawnApp.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Challenge.h"
#include "../../Lawn/CursorObject.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/Zombie.h"
#include "widget/WidgetManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace pvzp::mcp
{

bool TryPlantFromSlot(LawnApp* app, int slot, int row, int col, std::string* errOut)
{
	if (!app || !app->mBoard || !app->mBoard->mSeedBank)
	{
		if (errOut) *errOut = "No active board or seed bank.";
		return false;
	}
	Board* b = app->mBoard;
	const int maxRows = NumBoardRows(b);
	if (row < 0 || row >= maxRows || col < 0 || col >= 9)
	{
		if (errOut) *errOut = "Invalid grid coordinates.";
		return false;
	}
	if (slot < 0 || slot >= b->mSeedBank->mNumPackets || slot >= SEEDBANK_MAX)
	{
		if (errOut) *errOut = "Invalid seed bank slot.";
		return false;
	}

	SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
	if (sp.mPacketType == SeedType::SEED_NONE || !sp.mActive)
	{
		if (errOut) *errOut = "Seed slot is not ready.";
		return false;
	}
	SeedType effectiveSeed = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
		? sp.mImitaterType : sp.mPacketType;
	PlantFusionType fusion = PlantFusionType::FUSION_NONE;
	Plant* fusionTarget = (effectiveSeed != SeedType::SEED_NONE)
		? b->FindFusionTargetAt(col, row, effectiveSeed, fusion) : nullptr;
	int cost = 0;
	if (!b->HasConveyorBeltSeedBank())
	{
		cost = fusionTarget ? b->GetFusionCost(fusion) : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
	}
	if (!b->HasConveyorBeltSeedBank() && !b->CanTakeSunMoney(cost))
	{
		if (errOut) *errOut = "Not enough sun.";
		return false;
	}
	PlantingReason reason = b->CanPlantAt(col, row, effectiveSeed);
	if (reason != PlantingReason::PLANTING_OK)
	{
		if (errOut) *errOut = "Cannot plant: " + PlantingReasonName(reason);
		return false;
	}

	b->RefreshSeedPacketFromCursor();
	sp.MouseDown(sp.mX + 10, sp.mY + 10, 1);
	if (b->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
	{
		b->RefreshSeedPacketFromCursor();
		if (errOut) *errOut = "Failed to pick up seed packet from slot.";
		return false;
	}

	b->MouseDownWithPlant(b->GridToPixelX(col, row) + 40, b->GridToPixelY(col, row) + 40, 1);
	b->RefreshSeedPacketFromCursor();
	if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
	return true;
}

bool IsBossBallActive(Board* b, bool* outIsFireBall, int* outRow)
{
	if (!b) return false;
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z) || z->mZombieType != ZombieType::ZOMBIE_BOSS) continue;
		bool active = (z->mBossFireBallReanimID != ReanimationID::REANIMATIONID_NULL ||
			z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT);
		if (active && z->mFireballRow >= 0)
		{
			if (outIsFireBall) *outIsFireBall = z->mIsFireBall;
			if (outRow) *outRow = z->mFireballRow;
			return true;
		}
	}
	return false;
}

bool IsBossHeadVulnerable(Board* b)
{
	if (!b) return false;
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z) || z->mZombieType != ZombieType::ZOMBIE_BOSS) continue;
		if (z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_IDLE_BEFORE_SPIT ||
			z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT ||
			z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_IDLE_AFTER_SPIT)
			return true;
	}
	return false;
}

int CountConveyorPackets(Board* b, SeedType filter)
{
	if (!b || !b->mSeedBank || !b->HasConveyorBeltSeedBank()) return 0;
	int count = 0;
	int n = std::min(b->mSeedBank->mNumPackets, static_cast<int>(SEEDBANK_MAX));
	for (int i = 0; i < n; ++i)
	{
		const SeedPacket& sp = b->mSeedBank->mSeedPackets[i];
		if (sp.mPacketType == SeedType::SEED_NONE || !sp.mActive) continue;
		if (filter != SeedType::SEED_NONE && sp.mPacketType != filter && sp.mImitaterType != filter)
			continue;
		++count;
	}
	return count;
}

bool IsLevelEnding(Board* b)
{
	if (!b) return false;
	return b->mLevelComplete || b->mLevelAwardSpawned ||
		b->mNextSurvivalStageCounter > 0 || b->mBoardFadeOutCounter >= 0;
}

int EstimateZombieSpeedPxPerSec(const Zombie* z)
{
	if (!z || z->mZombieType == ZombieType::ZOMBIE_BOSS) return 0;
	if (z->mIceTrapCounter > 0 || z->mButteredCounter > 0 || z->mIsEating) return 0;
	if (z->mZombiePhase == ZombiePhase::PHASE_DIGGER_WALKING) return 0; // moving right, not toward col 0

	float scale = 70.0f;
	switch (z->mZombieType)
	{
	case ZombieType::ZOMBIE_ZAMBONI:
	case ZombieType::ZOMBIE_CATAPULT:
	case ZombieType::ZOMBIE_BALLOON:
	case ZombieType::ZOMBIE_BOBSLED:
	case ZombieType::ZOMBIE_DOLPHIN_RIDER:
	case ZombieType::ZOMBIE_POLEVAULTER:
	case ZombieType::ZOMBIE_FOOTBALL:
		scale = 95.0f;
		break;
	default:
		scale = 70.0f;
		break;
	}
	float pxPerSec = std::max(0.0f, z->mVelX) * scale;
	if (z->mChilledCounter > 0) pxPerSec *= 0.5f;
	return static_cast<int>(std::llround(pxPerSec));
}

} // namespace pvzp::mcp

using namespace pvzp::mcp;

namespace
{

int FindReadyAffordableSlotForSeed(Board* b, SeedType seed)
{
	if (!b || !b->mSeedBank || seed == SeedType::SEED_NONE) return -1;
	SeedBankQuery q;
	q.valid = true;
	q.imitaterOnly = false;
	q.targetSeed = seed;
	int slot = FindSeedSlotInBank(b, q, true);
	if (slot < 0 || slot >= b->mSeedBank->mNumPackets || slot >= SEEDBANK_MAX) return -1;
	const SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
	if (!sp.mActive || sp.mPacketType == SeedType::SEED_NONE) return -1;
	int cost = b->HasConveyorBeltSeedBank() ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
	if (!b->HasConveyorBeltSeedBank() && !b->CanTakeSunMoney(cost)) return -1;
	return slot;
}

int FindReadyAffordableSlotForQuery(Board* b, const SeedBankQuery& q)
{
	if (!b || !b->mSeedBank || !q.valid) return -1;
	int slot = FindSeedSlotInBank(b, q, true);
	if (slot < 0 || slot >= b->mSeedBank->mNumPackets || slot >= SEEDBANK_MAX) return -1;
	const SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
	if (!sp.mActive || sp.mPacketType == SeedType::SEED_NONE) return -1;
	int cost = b->HasConveyorBeltSeedBank() ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
	if (!b->HasConveyorBeltSeedBank() && !b->CanTakeSunMoney(cost)) return -1;
	return slot;
}

} // namespace

void McpServer::Impl::ResetReflexQueueForNewLevel(Board* b)
{
	int curLevel = b ? b->mLevel : -1;
	int curStage = (b && b->mChallenge) ? b->mChallenge->mSurvivalStage : -1;
	if (b != reflexBoardPtr || curLevel != reflexBoardLevel || curStage != reflexSurvivalStage)
	{
		reflex.plantQueue.clear();
		reflexBoardPtr = b;
		reflexBoardLevel = curLevel;
		reflexSurvivalStage = curStage;
	}
}

void McpServer::Impl::RunStandingReflexes(LawnApp* app)
{
	if (!app || !app->mBoard || app->mGameScene != GameScenes::SCENE_PLAYING) return;
	Board* b = app->mBoard;
	ResetReflexQueueForNewLevel(b);
	if (b->mPaused || app->GetDialogCount() > 0 || IsLevelEnding(b)) return;
	if (!reflex.autoCounterBossBall && !reflex.autoRepairPumpkin &&
		!reflex.autoRepairWallnut && reflex.plantQueue.empty())
		return;

	auto pushReflexEvent = [&](const std::string& kind, SeedType seed, int row, int col, const std::string& detail) {
		json ev = {
			{"reflex", kind},
			{"seed", SeedCanonicalName(seed)},
			{"row", row},
			{"col", col},
			{"tick", b->mMainCounter},
			{"detail", detail}
		};
		if (pendingReflexEvents.size() >= 32)
			pendingReflexEvents.erase(pendingReflexEvents.begin());
		pendingReflexEvents.push_back(ev);
		RecordTrace("reflex", kind, ev, 0, false, detail);
	};

	const int maxRows = NumBoardRows(b);

	// 1. Highest priority: counter Dr. Zomboss fireball (Ice-shroom) / iceball (Jalapeno)
	if (reflex.autoCounterBossBall)
	{
		bool isFire = false;
		int ballRow = -1;
		if (IsBossBallActive(b, &isFire, &ballRow) && ballRow >= 0 && ballRow < maxRows)
		{
			if (isFire)
			{
				int slot = FindReadyAffordableSlotForSeed(b, SeedType::SEED_ICESHROOM);
				if (slot >= 0)
				{
					// Ice-shroom is global; find any valid tile (prefer col 0..8 on ballRow, then any row).
					bool planted = false;
					for (int pass = 0; pass < 2 && !planted; ++pass)
					{
						for (int r = 0; r < maxRows && !planted; ++r)
						{
							if (pass == 0 && r != ballRow) continue;
							for (int c = 0; c < 9 && !planted; ++c)
							{
								if (b->CanPlantAt(c, r, SeedType::SEED_ICESHROOM) == PlantingReason::PLANTING_OK &&
									TryPlantFromSlot(app, slot, r, c))
								{
									pushReflexEvent("counter_boss_fireball", SeedType::SEED_ICESHROOM, r, c,
										"countered fireball on row " + std::to_string(ballRow));
									planted = true;
								}
							}
						}
					}
					if (planted) return;
				}
			}
			else
			{
				int slot = FindReadyAffordableSlotForSeed(b, SeedType::SEED_JALAPENO);
				if (slot >= 0)
				{
					for (int c = 8; c >= 0; --c)
					{
						if (b->CanPlantAt(c, ballRow, SeedType::SEED_JALAPENO) == PlantingReason::PLANTING_OK &&
							TryPlantFromSlot(app, slot, ballRow, c))
						{
							pushReflexEvent("counter_boss_iceball", SeedType::SEED_JALAPENO, ballRow, c,
								"countered iceball on row " + std::to_string(ballRow));
							return;
						}
					}
				}
			}
		}
	}

	// 2. Auto-repair critically damaged Pumpkins (Wall-nut First Aid)
	if (reflex.autoRepairPumpkin)
	{
		int slot = FindReadyAffordableSlotForSeed(b, SeedType::SEED_PUMPKINSHELL);
		if (slot >= 0)
		{
			Plant* worst = nullptr;
			int worstPct = reflex.pumpkinRepairHpPct + 1;
			for (Plant* p : b->mPlants)
			{
				if (p->mDead || p->mSquished || p->mSeedType != SeedType::SEED_PUMPKINSHELL) continue;
				if (p->mPlantMaxHealth <= 0) continue;
				int pct = (std::max(0, p->mPlantHealth) * 100) / p->mPlantMaxHealth;
				if (pct <= reflex.pumpkinRepairHpPct && pct < worstPct &&
					b->CanPlantAt(p->mPlantCol, p->mRow, SeedType::SEED_PUMPKINSHELL) == PlantingReason::PLANTING_OK)
				{
					worst = p;
					worstPct = pct;
				}
			}
			if (worst && TryPlantFromSlot(app, slot, worst->mRow, worst->mPlantCol))
			{
				pushReflexEvent("repair_pumpkin", SeedType::SEED_PUMPKINSHELL, worst->mRow, worst->mPlantCol,
					"repaired pumpkin at " + std::to_string(worstPct) + "% HP");
				return;
			}
		}
	}

	// 3. Auto-repair critically damaged Wall-nuts / Tall-nuts
	if (reflex.autoRepairWallnut)
	{
		Plant* worst = nullptr;
		int worstPct = reflex.wallnutRepairHpPct + 1;
		int worstSlot = -1;
		for (Plant* p : b->mPlants)
		{
			if (p->mDead || p->mSquished) continue;
			if (p->mSeedType != SeedType::SEED_WALLNUT && p->mSeedType != SeedType::SEED_TALLNUT) continue;
			if (p->mPlantMaxHealth <= 0) continue;
			int pct = (std::max(0, p->mPlantHealth) * 100) / p->mPlantMaxHealth;
			if (pct <= reflex.wallnutRepairHpPct && pct < worstPct)
			{
				int slot = FindReadyAffordableSlotForSeed(b, p->mSeedType);
				if (slot >= 0 && b->CanPlantAt(p->mPlantCol, p->mRow, p->mSeedType) == PlantingReason::PLANTING_OK)
				{
					worst = p;
					worstPct = pct;
					worstSlot = slot;
				}
			}
		}
		if (worst && worstSlot >= 0 && TryPlantFromSlot(app, worstSlot, worst->mRow, worst->mPlantCol))
		{
			pushReflexEvent("repair_nut", worst->mSeedType, worst->mRow, worst->mPlantCol,
				"repaired nut at " + std::to_string(worstPct) + "% HP");
			return;
		}
	}

	// 4. Execute first ready standing build order from plantQueue
	for (auto it = reflex.plantQueue.begin(); it != reflex.plantQueue.end(); )
	{
		if (it->expiresAtMainCounter > 0 && b->mMainCounter >= it->expiresAtMainCounter)
		{
			it = reflex.plantQueue.erase(it);
			continue;
		}
		int slot = FindReadyAffordableSlotForQuery(b, it->query);
		if (slot >= 0)
		{
			const SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
			SeedType eff = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
				? sp.mImitaterType : sp.mPacketType;
			if (b->CanPlantAt(it->col, it->row, eff) == PlantingReason::PLANTING_OK &&
				TryPlantFromSlot(app, slot, it->row, it->col))
			{
				pushReflexEvent("plant_queue", eff, it->row, it->col, "planted queued " + it->seedLabel);
				reflex.plantQueue.erase(it);
				return;
			}
		}
		++it;
	}
}

McpServer::Impl::json McpServer::Impl::ExecuteSetReflexesTool(LawnApp* app, const json& args)
{
	TouchAiActivity();
	Board* b = app ? app->mBoard : nullptr;
	ResetReflexQueueForNewLevel(b);

	if (JsonGetBool(args, "disable_all", false))
	{
		reflex.autoRepairPumpkin = false;
		reflex.autoRepairWallnut = false;
		reflex.autoCounterBossBall = false;
		reflex.plantQueue.clear();
	}
	if (args.contains("auto_repair_pumpkin") && args["auto_repair_pumpkin"].is_boolean())
		reflex.autoRepairPumpkin = args["auto_repair_pumpkin"].get<bool>();
	if (args.contains("pumpkin_repair_hp_pct") && args["pumpkin_repair_hp_pct"].is_number())
		reflex.pumpkinRepairHpPct = static_cast<int>(std::clamp<int64_t>(JsonGetInt64(args, "pumpkin_repair_hp_pct", reflex.pumpkinRepairHpPct), 5, 90));
	if (args.contains("auto_repair_wallnut") && args["auto_repair_wallnut"].is_boolean())
		reflex.autoRepairWallnut = args["auto_repair_wallnut"].get<bool>();
	if (args.contains("wallnut_repair_hp_pct") && args["wallnut_repair_hp_pct"].is_number())
		reflex.wallnutRepairHpPct = static_cast<int>(std::clamp<int64_t>(JsonGetInt64(args, "wallnut_repair_hp_pct", reflex.wallnutRepairHpPct), 5, 90));
	if (args.contains("auto_counter_boss_ball") && args["auto_counter_boss_ball"].is_boolean())
		reflex.autoCounterBossBall = args["auto_counter_boss_ball"].get<bool>();
	if (JsonGetBool(args, "clear_queue", false))
		reflex.plantQueue.clear();

	if (args.contains("plant_queue"))
	{
		if (!args["plant_queue"].is_array())
			return MakeToolError("'plant_queue' must be an array of {seed, row, col, max_wait_sec?} objects.");
		if (!JsonGetBool(args, "append_queue", false))
			reflex.plantQueue.clear();
		const int maxRows = b ? NumBoardRows(b) : 6;
		for (const auto& item : args["plant_queue"])
		{
			if (reflex.plantQueue.size() >= 16) break;
			if (!item.is_object() || !item.contains("seed")) continue;
			SeedBankQuery q = ParseSeedBankQuery(item["seed"]);
			int64_t r64 = JsonGetInt64(item, "row", -1);
			int64_t c64 = JsonGetInt64(item, "col", -1);
			if (!q.valid || r64 < 0 || r64 >= maxRows || c64 < 0 || c64 >= 9) continue;
			QueuedPlantOrder ord;
			ord.query = q;
			ord.seedLabel = item["seed"].is_string() ? item["seed"].get<std::string>() : SeedCanonicalName(q.targetSeed);
			ord.row = static_cast<int>(r64);
			ord.col = static_cast<int>(c64);
			double waitSec = JsonGetDouble(item, "max_wait_sec", 0.0);
			if (waitSec > 0.0 && b)
				ord.expiresAtMainCounter = b->mMainCounter + static_cast<int>(std::llround(std::clamp(waitSec, 1.0, 300.0) * 100.0));
			reflex.plantQueue.push_back(std::move(ord));
		}
	}

	json qJson = json::array();
	for (const auto& ord : reflex.plantQueue)
	{
		qJson.push_back({{"seed", ord.seedLabel}, {"row", ord.row}, {"col", ord.col}});
	}
	json res = {
		{"auto_repair_pumpkin", reflex.autoRepairPumpkin},
		{"pumpkin_repair_hp_pct", reflex.pumpkinRepairHpPct},
		{"auto_repair_wallnut", reflex.autoRepairWallnut},
		{"wallnut_repair_hp_pct", reflex.wallnutRepairHpPct},
		{"auto_counter_boss_ball", reflex.autoCounterBossBall},
		{"plant_queue", std::move(qJson)},
		{"pending_events_count", pendingReflexEvents.size()}
	};
	return MakeToolTextResult(res);
}

void McpServer::Impl::RecordTrace(const std::string& kind, const std::string& name, const json& args, int durationMs, bool isError, const std::string& summary)
{
	auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	TraceEntry entry;
	entry.timestampMs = nowMs;
	entry.kind = kind;
	entry.name = name;
	entry.args = args;
	entry.durationMs = durationMs;
	entry.isError = isError;
	entry.summary = summary;

	std::scoped_lock lk(traceMutex);
	entry.seq = nextTraceSeq++;
	if (traceLog.size() >= kMaxTraceEntries)
		traceLog.pop_front();
	traceLog.push_back(std::move(entry));
}

McpServer::Impl::json McpServer::Impl::BuildTraceJson(size_t limit, bool clearAfter)
{
	json entries = json::array();
	{
		std::scoped_lock lk(traceMutex);
		size_t count = std::min(limit, traceLog.size());
		size_t start = traceLog.size() - count;
		for (size_t i = start; i < traceLog.size(); ++i)
		{
			const auto& e = traceLog[i];
			entries.push_back({
				{"seq", e.seq},
				{"timestamp_ms", e.timestampMs},
				{"kind", e.kind},
				{"name", e.name},
				{"args", e.args},
				{"duration_ms", e.durationMs},
				{"is_error", e.isError},
				{"summary", e.summary}
			});
		}
		if (clearAfter)
			traceLog.clear();
	}
	return {
		{"count", entries.size()},
		{"max_capacity", kMaxTraceEntries},
		{"entries", std::move(entries)}
	};
}

#endif // PVZP_ENABLE_MCP
