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
#include "../../Lawn/Cutscene.h"
#include "../../Lawn/LawnMower.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/Zombie.h"
#include "../../Lawn/System/Music.h"
#include "../../Lawn/Widget/SeedChooserScreen.h"

#include <algorithm>
#include <cmath>

using namespace pvzp::mcp;

std::string McpServer::Impl::SpeedModeName() const
{
	switch (speedMode)
	{
	case SpeedMode::Flow:      return "flow";
	case SpeedMode::Fixed:     return "fixed";
	case SpeedMode::StepPause: return "step_pause";
	default:                   return "flow";
	}
}

pvzp::mcp::SpeedTelemetry McpServer::Impl::GetSpeedTelemetry() const
{
	SpeedTelemetry st;
	st.mode = SpeedModeName();
	st.aiPaused = aiPaused;
	st.aiSlowMo = aiSlowMo;
	st.safetyBraked = slowMoSafetyBraked;
	st.advancing = (activeAdvance != nullptr);
	st.currentSpeed = currentSpeed;
	st.targetSpeed = targetSpeed;
	st.thinkSpeed = thinkSpeed;
	st.combatSpeed = combatSpeed;
	st.safeSpeed = safeSpeed;
	st.maxSpeed = maxSpeed;
	return st;
}

bool McpServer::Impl::IsEmergencyDanger(Board* b)
{
	if (!b) return false;
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z)) continue;
		if (z->mZombieType == ZombieType::ZOMBIE_BOSS) continue;
		if (z->mPosX < 65.0f) return true;
	}
	for (LawnMower* lm : b->mLawnMowers)
	{
		if (!lm->mDead && lm->mMowerState == LawnMowerState::MOWER_TRIGGERED)
			return true;
	}
	return false;
}

bool McpServer::Impl::IsCrazyDaveActive(LawnApp* app)
{
	if (!app) return false;
	if (app->mCrazyDaveState != CrazyDaveState::CRAZY_DAVE_OFF || app->mCrazyDaveMessageIndex != -1)
		return true;
	if (app->mBoard)
	{
		if (app->mBoard->IsScaryPotterDaveTalking())
			return true;
		if (app->mBoard->mCutScene && app->mBoard->mCutScene->IsShowingCrazyDave())
			return true;
	}
	return false;
}

bool McpServer::Impl::IsInteractiveIntro(LawnApp* app)
{
	if (!app || !app->mBoard) return false;
	Board* b = app->mBoard;
	if (IsCrazyDaveActive(app))
		return true;
	if (b->mCutScene && b->mCutScene->IsInShovelTutorial())
		return true;
	if (app->mGameMode == GameMode::GAMEMODE_UPSELL)
		return true;
	if (app->mGameScene == GameScenes::SCENE_LEVEL_INTRO)
	{
		if (b->mCutScene && b->mCutScene->mSeedChoosing)
			return true;
		if (app->mSeedChooserScreen && app->mSeedChooserScreen->mMouseVisible)
			return true;
	}
	return false;
}

bool McpServer::Impl::IsPureCutscene(LawnApp* app)
{
	if (!app || !app->mBoard) return false;
	Board* b = app->mBoard;
	if (b->mPaused || IsInteractiveIntro(app))
		return false;
	if (app->mGameScene == GameScenes::SCENE_LEVEL_INTRO)
		return true;
	if (app->mGameScene == GameScenes::SCENE_PLAYING)
	{
		// Survival stage-end banner, victory fadeout, or stage completion transition:
		// non-combat cutscene with no danger; fast-forward instead of slow-mo.
		if (b->mNextSurvivalStageCounter > 0 || b->mBoardFadeOutCounter >= 0 || b->mLevelComplete)
			return true;
	}
	return false;
}

double McpServer::Impl::ComputeCutsceneSpeed() const
{
	return std::clamp(std::max(safeSpeed, 4.0), 1.0, maxSpeed);
}

double McpServer::Impl::ComputeBoardAutoSpeed(LawnApp* app) const
{
	if (!app || !app->mBoard) return 1.0;
	if (IsInteractiveIntro(app))
		return 1.0;
	if (IsPureCutscene(app))
		return ComputeCutsceneSpeed();
	Board* b = app->mBoard;
	int liveCount = 0;
	int minCol = 9;
	bool anyEating = false;
	bool anyHighThreat = false;
	bool eatingClose = false;
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z)) continue;
		if (z->mZombieType == ZombieType::ZOMBIE_BOSS)
		{
			// Zomboss origin mPosX is 0.0 (hitbox offset +700); don't treat it as a col-0 walker.
			// Slow to combat speed only while spitting/rolling a fireball or iceball.
			if (z->mBossFireBallReanimID != ReanimationID::REANIMATIONID_NULL ||
				z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT ||
				z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_IDLE_BEFORE_SPIT)
			{
				anyHighThreat = true;
				++liveCount;
			}
			continue;
		}
		++liveCount;
		int col = b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY));
		minCol = std::min(minCol, col);
		if (z->mIsEating)
		{
			anyEating = true;
			if (col <= 3) eatingClose = true;
		}
		if (IsHighThreatZombie(z->mZombieType))
			anyHighThreat = true;
	}

	double target = safeSpeed;
	if (liveCount == 0 || (minCol >= 7 && !anyEating && !anyHighThreat))
	{
		target = safeSpeed;
	}
	else if (minCol <= 2 || eatingClose)
	{
		target = std::min(combatSpeed, 1.0);
	}
	else if (minCol <= 4 || anyEating || anyHighThreat)
	{
		target = combatSpeed;
	}
	else
	{
		// Zombies in col 5..6, light skirmish: clean integer 2x gear
		target = std::min(safeSpeed, std::max(combatSpeed, 2.0));
	}
	return std::clamp(target, 0.1, maxSpeed);
}

int McpServer::Impl::StepSmoothedTicks(double desiredSpeed, int defaultCount, int maxAllowedTicks)
{
	targetSpeed = std::clamp(desiredSpeed, 0.0, maxSpeed);
	if (targetSpeed <= 0.001)
	{
		currentSpeed = 0.0;
		tickAccumulator = 0.0;
		gearHoldTicks = 0;
		gearDirection = 0;
		return 0;
	}

	// Reset hold timer immediately if acceleration/deceleration direction flips
	int newDir = (targetSpeed > currentSpeed + 0.01) ? 1 : ((targetSpeed < currentSpeed - 0.01) ? -1 : 0);
	if (newDir != 0 && gearDirection != 0 && newDir != gearDirection)
		gearHoldTicks = 0;
	if (newDir != 0)
		gearDirection = newDir;

	// Clean gear-stepped transitions avoid fractional 0/1/2 tick judder on 60Hz displays:
	// - Accelerating out of slow-mo (< 1.0) jumps straight to steady 1.0x (never crawls through 0.3..0.9 stutter band).
	// - Between >= 1.0 gears, holds each integer gear cleanly (1x -> 2x -> 3x) for ~140ms.
	// - Decelerating into slow-mo steps cleanly via 1.0x -> 0.5x -> target (exact reciprocals, uniform frame spacing).
	if (targetSpeed >= 1.0 && currentSpeed < 1.0)
	{
		currentSpeed = 1.0;
		tickAccumulator = 0.0;
		gearHoldTicks = (targetSpeed > 1.01) ? 12 : 0;
	}
	else if (std::abs(targetSpeed - currentSpeed) < 0.01)
	{
		currentSpeed = targetSpeed;
		gearHoldTicks = 0;
		gearDirection = 0;
	}
	else if (gearHoldTicks > 0)
	{
		--gearHoldTicks;
	}
	else if (targetSpeed > currentSpeed)
	{
		if (currentSpeed >= 1.0)
		{
			double nextGear = std::floor(currentSpeed + 1e-6) + 1.0;
			currentSpeed = std::min(targetSpeed, nextGear);
			gearHoldTicks = (currentSpeed < targetSpeed - 0.01) ? 14 : 0;
		}
		else
		{
			currentSpeed = targetSpeed;
		}
		tickAccumulator = 0.0;
	}
	else
	{
		// Decelerating (targetSpeed < currentSpeed)
		if (currentSpeed > 1.0)
		{
			double nextGear = std::ceil(currentSpeed - 1e-6) - 1.0;
			currentSpeed = std::max(targetSpeed, std::max(1.0, nextGear));
			gearHoldTicks = (currentSpeed > targetSpeed + 0.01) ? 8 : 0;
		}
		else if (currentSpeed > 0.501 && targetSpeed < 0.499)
		{
			currentSpeed = 0.5;
			gearHoldTicks = 10;
		}
		else
		{
			currentSpeed = targetSpeed;
			gearHoldTicks = 0;
		}
		tickAccumulator = 0.0;
	}

	tickAccumulator += currentSpeed * static_cast<double>(std::max(1, defaultCount));
	int rawSteps = static_cast<int>(std::floor(tickAccumulator + 1e-9));
	int steps = std::clamp(rawSteps, 0, maxAllowedTicks);
	tickAccumulator -= static_cast<double>(steps);
	if (rawSteps > maxAllowedTicks)
		tickAccumulator = std::min(tickAccumulator, 0.999999);
	return steps;
}

void McpServer::Impl::TouchAiActivity()
{
	if (aiSlowMo)
	{
		slowMoElapsedTicks = 0;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
	}
}


void McpServer::Impl::ApplyAiAudioPause(LawnApp* app, bool pause)
{
	if (audioPausedByAi == pause) return;
	audioPausedByAi = pause;
	if (app->mSoundSystem) app->mSoundSystem->GamePause(pause);
	if (app->mMusic) app->mMusic->GameMusicPause(pause);
}

void McpServer::Impl::FinishAdvanceJob(LawnApp* app, const std::string& reason)
{
	if (!activeAdvance) return;
	auto job = std::move(activeAdvance);
	gearHoldTicks = 0;
	gearDirection = 0;
	tickAccumulator = 0.0;

	if (job->idleMode == IdleMode::Pause)
	{
		aiPaused = true;
		aiSlowMo = false;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		currentSpeed = 0.0;
		targetSpeed = 0.0;
	}
	else if (job->idleMode == IdleMode::SlowMo)
	{
		aiPaused = false;
		aiSlowMo = true;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		slowMoElapsedTicks = 0;
		if (IsInteractiveIntro(app))
			targetSpeed = 1.0;
		else if (IsPureCutscene(app))
			targetSpeed = ComputeCutsceneSpeed();
		else
			targetSpeed = std::clamp(thinkSpeed, 0.05, maxSpeed);
		ApplyAiAudioPause(app, false);
	}
	else
	{
		aiPaused = false;
		aiSlowMo = false;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		ApplyAiAudioPause(app, false);
	}

	std::vector<json> firedReflex = std::move(pendingReflexEvents);
	pendingReflexEvents.clear();

	json out = {
		{"stop_reason", reason},
		{"ticks_advanced", job->elapsedTicks},
		{"seconds_advanced", job->elapsedTicks / 100.0},
		{"auto_collected", job->collectedCount},
		{"state", BuildObserveJson(app, GetSpeedTelemetry(), job->includeAscii, job->observeMode, &observeBaseline, &firedReflex)}
	};
	if (!firedReflex.empty())
		out["reflex_events"] = firedReflex;
	RecordTrace("pacing", "advance_done",
		{{"stop_reason", reason}, {"ticks", job->elapsedTicks}, {"collected", job->collectedCount}, {"reflex_count", firedReflex.size()}},
		0, false, reason);
	try { job->promise.set_value(MakeToolTextResult(out)); } catch (...) {}
}

bool McpServer::Impl::CheckSeedReady(Board* b, const SeedBankQuery& q, int slot)
{
	if (!b || !b->mSeedBank) return false;
	if (slot >= 0 && slot < b->mSeedBank->mNumPackets && slot < SEEDBANK_MAX)
	{
		const SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
		if (sp.mPacketType == SeedType::SEED_NONE || !sp.mActive) return false;
		int cost = b->HasConveyorBeltSeedBank() ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
		return b->HasConveyorBeltSeedBank() || b->CanTakeSunMoney(cost);
	}
	if (q.valid)
	{
		int found = FindSeedSlotInBank(b, q, true);
		if (found >= 0)
		{
			const SeedPacket& sp = b->mSeedBank->mSeedPackets[found];
			if (sp.mActive)
			{
				int cost = b->HasConveyorBeltSeedBank() ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
				if (b->HasConveyorBeltSeedBank() || b->CanTakeSunMoney(cost)) return true;
			}
		}
	}
	return false;
}



int McpServer::Impl::ComputeUpdateCount(LawnApp* app, int theDefaultCount)
{
	const bool inLevelScene = (app->mGameScene == GameScenes::SCENE_PLAYING ||
		app->mGameScene == GameScenes::SCENE_LEVEL_INTRO) && app->mBoard != nullptr;
	if (!inLevelScene)
	{
		if (activeAdvance)
			FinishAdvanceJob(app, "left_level:" + SceneName(app->mGameScene));
		if (aiPaused || aiSlowMo || slowMoSafetyBraked)
		{
			aiPaused = false;
			aiSlowMo = false;
			slowMoSafetyBraked = false;
			slowMoEmergencyFrozen = false;
			slowMoElapsedTicks = 0;
			gearHoldTicks = 0;
			gearDirection = 0;
			ApplyAiAudioPause(app, false);
		}
		currentSpeed = 1.0;
		targetSpeed = 1.0;
		tickAccumulator = 0.0;
		return theDefaultCount;
	}
	if (app->GetDialogCount() > 0)
	{
		if (activeAdvance)
			FinishAdvanceJob(app, "blocked_by_dialog");
		return theDefaultCount;
	}

	if (activeAdvance)
	{
		if (app->mBoard && app->mBoard->mPaused)
		{
			FinishAdvanceJob(app, "board_paused");
			return 0;
		}
		if (activeAdvance->remainingTicks <= 0)
		{
			FinishAdvanceJob(app, "time_elapsed");
			return 0;
		}
		double desired = activeAdvance->useAutoSpeed
			? ComputeBoardAutoSpeed(app)
			: std::clamp(activeAdvance->explicitSpeed, 0.25, maxSpeed);
		int cap = std::min(20, activeAdvance->remainingTicks);
		return StepSmoothedTicks(desired, theDefaultCount, cap);
	}

	if (aiPaused)
	{
		currentSpeed = 0.0;
		targetSpeed = 0.0;
		tickAccumulator = 0.0;
		return 0;
	}

	if (aiSlowMo)
	{
		// Keep interactive intro states (Seed Chooser, Crazy Dave, Shovel Tutorial) at natural 1x.
		if (McpServer::Impl::IsInteractiveIntro(app))
		{
			slowMoElapsedTicks = 0;
			slowMoSafetyBraked = false;
			slowMoEmergencyFrozen = false;
			currentSpeed = 1.0;
			targetSpeed = 1.0;
			tickAccumulator = 0.0;
			gearHoldTicks = 0;
			gearDirection = 0;
			return theDefaultCount;
		}
		// Fast-forward non-interactive cutscenes (survival stage-end banner, victory fadeout,
		// intro camera pan, seed chooser slide-in/out, Ready-Set-Plant) even while AI is thinking.
		if (McpServer::Impl::IsPureCutscene(app))
		{
			slowMoElapsedTicks = 0;
			slowMoSafetyBraked = false;
			slowMoEmergencyFrozen = false;
			return StepSmoothedTicks(ComputeCutsceneSpeed(), theDefaultCount, 20);
		}
		if (slowMoEmergencyFrozen || McpServer::Impl::IsEmergencyDanger(app->mBoard))
		{
			slowMoSafetyBraked = true;
			slowMoEmergencyFrozen = true;
			currentSpeed = 0.0;
			targetSpeed = 0.0;
			tickAccumulator = 0.0;
			gearHoldTicks = 0;
			return 0;
		}
		if (slowMoSafetyBraked)
		{
			// Soft timeout brake: ultra-slow 0.05x breathing instead of hard dead-freeze
			return StepSmoothedTicks(0.05, theDefaultCount, 1);
		}
		return StepSmoothedTicks(thinkSpeed, theDefaultCount, 1);
	}

	// Continuous play (not advancing, not paused, not in bullet-time slow-mo)
	if (!aiControlActive)
		return theDefaultCount;

	if (speedMode == McpServer::Impl::SpeedMode::Flow)
		return StepSmoothedTicks(ComputeBoardAutoSpeed(app), theDefaultCount, 20);
	if (speedMode == McpServer::Impl::SpeedMode::Fixed)
		return StepSmoothedTicks(fixedSpeed, theDefaultCount, 20);
	return theDefaultCount;
}

void McpServer::Impl::OnManualSpeedChanged(LawnApp* app)
{
	if (activeAdvance) return;
	aiControlActive = false;
	aiPaused = false;
	aiSlowMo = false;
	slowMoSafetyBraked = false;
	slowMoEmergencyFrozen = false;
	slowMoElapsedTicks = 0;
	gearHoldTicks = 0;
	gearDirection = 0;
	tickAccumulator = 0.0;
	ApplyAiAudioPause(app, false);
}

bool McpServer::Impl::OnAfterGameTick(LawnApp* app)
{
	Board* b = app->mBoard;
	auto* job = activeAdvance.get();
	if (!job)
	{
		if (aiSlowMo)
		{
			if (app->mAutoCollect && b && app->mGameScene == GameScenes::SCENE_PLAYING)
				CollectDrops(b, false, false);
			RunStandingReflexes(app);
			if (McpServer::Impl::IsPureCutscene(app) || McpServer::Impl::IsInteractiveIntro(app))
			{
				slowMoElapsedTicks = 0;
				slowMoSafetyBraked = false;
				slowMoEmergencyFrozen = false;
				return true;
			}
			if (app->mGameScene == GameScenes::SCENE_PLAYING)
			{
				slowMoElapsedTicks++;
				if (McpServer::Impl::IsEmergencyDanger(b))
				{
					slowMoSafetyBraked = true;
					slowMoEmergencyFrozen = true;
					return false;
				}
				if (slowMoElapsedTicks >= slowMoMaxGameTicks)
				{
					slowMoSafetyBraked = true;
				}
			}
			return true;
		}
		if (aiControlActive && speedMode == McpServer::Impl::SpeedMode::Flow &&
			b && app->mGameScene == GameScenes::SCENE_PLAYING)
		{
			if (app->mAutoCollect)
				CollectDrops(b, false, false);
			RunStandingReflexes(app);
		}
		return !aiPaused;
	}

	if (app->GetDialogCount() > 0)
	{
		FinishAdvanceJob(app, "blocked_by_dialog");
		return false;
	}
	if (b && b->mPaused)
	{
		FinishAdvanceJob(app, "board_paused");
		return false;
	}

	job->elapsedTicks++;
	job->remainingTicks--;

	if ((job->autoCollect || app->mAutoCollect) && b && app->mGameScene == GameScenes::SCENE_PLAYING)
		job->collectedCount += CollectDrops(b, false, false);
	RunStandingReflexes(app);

	if (job->stopOnSceneChanged && app->mGameScene != job->initialScene)
	{
		FinishAdvanceJob(app, "scene_changed:" + SceneName(app->mGameScene));
		return false;
	}

	if (job->stopOnSeedChooserReady && IsSeedChooserActive(app))
	{
		FinishAdvanceJob(app, "seed_chooser_ready");
		return false;
	}

	if (b && app->mGameScene == GameScenes::SCENE_PLAYING)
	{
		if (job->stopOnZombieSpawned && CountLiveEnemyZombies(b) > job->initialZombieCount)
		{
			FinishAdvanceJob(app, "zombie_spawned");
			return false;
		}
		if (!job->stopOnZombieTypes.empty())
		{
			for (size_t i = 0; i < job->stopOnZombieTypes.size(); ++i)
			{
				ZombieType zt = job->stopOnZombieTypes[i];
				if (CountLiveZombiesOfType(b, zt) > job->initialZombieTypeCounts[i])
				{
					FinishAdvanceJob(app, "zombie_type_spawned:" + ZombieCanonicalName(zt));
					return false;
				}
			}
		}
		if (job->stopOnWaveChanged && b->mCurrentWave != job->initialWave)
		{
			FinishAdvanceJob(app, "wave_changed:" + std::to_string(b->mCurrentWave));
			return false;
		}
		if (job->stopOnCobReady && CountReadyCobs(b) > job->initialReadyCobs)
		{
			FinishAdvanceJob(app, "cob_ready");
			return false;
		}
		if (job->stopOnMowerTriggered && CountTriggeredMowers(b) > job->initialTriggeredMowers)
		{
			FinishAdvanceJob(app, "mower_triggered");
			return false;
		}
		if (job->stopOnZombieCrossedCol >= 0)
		{
			for (Zombie* z : b->mZombies)
			{
				if (!IsLiveEnemyZombie(z)) continue;
				if (z->mZombieType == ZombieType::ZOMBIE_BOSS) continue;
				int col = b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY));
				if (col <= job->stopOnZombieCrossedCol)
				{
					FinishAdvanceJob(app, "zombie_crossed_col:" + std::to_string(col));
					return false;
				}
			}
		}
		if (job->stopOnSunAtLeast >= 0 && b->mSunMoney >= job->stopOnSunAtLeast)
		{
			FinishAdvanceJob(app, "sun_at_least:" + std::to_string(b->mSunMoney));
			return false;
		}
		if ((job->stopOnSeedSlot >= 0 || job->stopOnSeedQuery.valid) &&
			CheckSeedReady(b, job->stopOnSeedQuery, job->stopOnSeedSlot))
		{
			FinishAdvanceJob(app, "seed_ready");
			return false;
		}
		if (job->stopOnPlantDamaged && TotalPlantHealth(b) < job->initialPlantHp)
		{
			FinishAdvanceJob(app, "plant_damaged");
			return false;
		}
		if (job->stopOnBossBallSpawned)
		{
			bool isFire = false;
			int ballRow = -1;
			bool active = IsBossBallActive(b, &isFire, &ballRow);
			if (active && !job->initialBossBallActive)
			{
				FinishAdvanceJob(app, std::string(isFire ? "boss_fireball:" : "boss_iceball:") + std::to_string(ballRow));
				return false;
			}
			if (!active) job->initialBossBallActive = false;
		}
		if (job->stopOnBossHeadDown)
		{
			bool vuln = IsBossHeadVulnerable(b);
			if (vuln && !job->initialBossHeadVulnerable)
			{
				FinishAdvanceJob(app, "boss_head_down");
				return false;
			}
			if (!vuln) job->initialBossHeadVulnerable = false;
		}
		if (job->stopOnConveyorReady && b->HasConveyorBeltSeedBank())
		{
			int curCount = CountConveyorPackets(b, job->stopOnConveyorSeed);
			if (curCount > job->initialConveyorCount)
			{
				FinishAdvanceJob(app, "conveyor_ready");
				return false;
			}
			if (curCount < job->initialConveyorCount)
				job->initialConveyorCount = curCount;
		}
		if (job->stopOnPlantHpBelowPct > 0)
		{
			for (Plant* p : b->mPlants)
			{
				if (p->mDead || p->mSquished || p->mPlantMaxHealth <= 0) continue;
				if (job->stopOnPlantHpFilter != SeedType::SEED_NONE && p->mSeedType != job->stopOnPlantHpFilter) continue;
				int pct = (std::max(0, p->mPlantHealth) * 100) / p->mPlantMaxHealth;
				uint32_t pid = static_cast<uint32_t>(b->mPlants.DataArrayGetID(p));
				if (pct <= job->stopOnPlantHpBelowPct)
				{
					if (job->initialLowHpPlants.find(pid) == job->initialLowHpPlants.end())
					{
						FinishAdvanceJob(app, "plant_hp_below:" + SeedCanonicalName(p->mSeedType) +
							"@(" + std::to_string(p->mRow) + "," + std::to_string(p->mPlantCol) + "):" + std::to_string(pct) + "%");
						return false;
					}
				}
				else
				{
					job->initialLowHpPlants.erase(pid);
				}
			}
		}
		if (job->stopOnLevelComplete)
		{
			bool ending = IsLevelEnding(b);
			if (ending && !job->initialLevelEnding)
			{
				FinishAdvanceJob(app, "level_complete");
				return false;
			}
			if (!ending) job->initialLevelEnding = false;
		}
	}

	if (job->remainingTicks <= 0)
	{
		FinishAdvanceJob(app, "time_elapsed");
		return false;
	}
	return true;
}

#endif // PVZP_ENABLE_MCP
