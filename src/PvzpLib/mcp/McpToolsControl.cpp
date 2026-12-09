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
#include "widget/WidgetManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace pvzp::mcp;

McpServer::Impl::json McpServer::Impl::RunOnMainThread(std::function<json()> fn, int timeoutMs)
{
	auto prom = std::make_shared<std::promise<json>>();
	auto fut = prom->get_future();
	{
		std::scoped_lock lk(queueMutex);
		if (shuttingDown)
			return MakeToolError("game shutting down");
		mainTasks.push(MainTask{
			[prom, fn = std::move(fn)]() {
				try { prom->set_value(fn()); }
				catch (const std::exception& e) { try { prom->set_value(MakeToolError(std::string("main thread exception: ") + e.what())); } catch (...) {} }
				catch (...) { try { prom->set_value(MakeToolError("internal exception on main thread")); } catch (...) {} }
			},
			[prom]() {
				try { prom->set_value(MakeToolError("game shutting down")); } catch (...) {}
			}
		});
	}
	if (fut.wait_for(std::chrono::milliseconds(timeoutMs)) != std::future_status::ready)
		return MakeToolError("timed out waiting for game main thread");
	try { return fut.get(); }
	catch (...) { return MakeToolError("game shutting down"); }
}

void McpServer::Impl::CancelPendingJobsOnShutdown()
{
	std::queue<MainTask> pending;
	{
		std::scoped_lock lk(queueMutex);
		shuttingDown = true;
		std::swap(pending, mainTasks);
	}
	while (!pending.empty())
	{
		auto task = std::move(pending.front());
		pending.pop();
		if (task.cancel) task.cancel();
	}
	if (activeAdvance)
	{
		try { activeAdvance->promise.set_value(MakeToolError("game shutting down")); } catch (...) {}
		activeAdvance.reset();
	}
	{
		std::scoped_lock lk(shotMutex);
		hasPendingShot.store(false);
		++shotGeneration;
		if (shotPromise.has_value())
		{
			try { shotPromise->set_value(MakeToolError("game shutting down")); } catch (...) {}
			shotPromise.reset();
		}
	}
}



void McpServer::Impl::PollMainThread()
{
	std::queue<McpServer::Impl::MainTask> batch;
	{
		std::scoped_lock lk(queueMutex);
		std::swap(batch, mainTasks);
	}
	while (!batch.empty())
	{
		auto task = std::move(batch.front());
		batch.pop();
		if (task.run) task.run();
	}
}

McpServer::Impl::json McpServer::Impl::ExecuteToolSync(LawnApp* app, const std::string& name, const json& args)
{
	if (name == "pvz_status")
		return MakeToolTextResult(BuildStatusJson(app, GetSpeedTelemetry()));

	if (name == "pvz_observe")
	{
		TouchAiActivity();
		bool includeAscii = JsonGetBool(args, "include_ascii", true);
		std::string modeStr = JsonGetString(args, "mode", JsonGetString(args, "observe_mode", "full"));
		ObserveMode mode = ParseObserveMode(modeStr, ObserveMode::Full);
		std::vector<json> firedReflex = std::move(pendingReflexEvents);
		pendingReflexEvents.clear();
		return MakeToolTextResult(BuildObserveJson(app, GetSpeedTelemetry(), includeAscii, mode, &observeBaseline, &firedReflex));
	}

	if (name == "pvz_set_reflexes")
		return ExecuteSetReflexesTool(app, args);

	if (name == "pvz_trace")
	{
		int64_t lim64 = JsonGetInt64(args, "limit", 20);
		size_t limit = static_cast<size_t>(std::clamp<int64_t>(lim64, 1, static_cast<int64_t>(kMaxTraceEntries)));
		bool clearAfter = JsonGetBool(args, "clear", false);
		return MakeToolTextResult(BuildTraceJson(limit, clearAfter));
	}

	if (name == "pvz_almanac")
	{
		TouchAiActivity();
		std::string category = JsonGetString(args, "category", "summary");
		std::string query = JsonGetString(args, "name", "");
		return MakeToolTextResult(BuildAlmanacJson(app->mBoard, category, query));
	}

	if (name == "pvz_set_speed")
	{
		aiControlActive = true;
		bool hasMode = args.contains("mode") && args["mode"].is_string();
		bool hasSpeed = args.contains("speed") && args["speed"].is_number();
		if (hasMode)
		{
			std::string m = NormalizeKey(args["mode"].get<std::string>());
			if (m == "flow" || m == "bullettime" || m == "auto") speedMode = SpeedMode::Flow;
			else if (m == "fixed" || m == "manual") speedMode = SpeedMode::Fixed;
			else if (m == "steppause" || m == "pause") speedMode = SpeedMode::StepPause;
			else return MakeToolError("Unknown speed mode (use 'flow', 'fixed', or 'step_pause').");
		}
		else if (hasSpeed)
		{
			speedMode = SpeedMode::Fixed;
		}
		if (hasSpeed)
			fixedSpeed = std::clamp(JsonGetDouble(args, "speed", fixedSpeed), 0.1, 20.0);
		if (args.contains("think_speed") && args["think_speed"].is_number())
			thinkSpeed = std::clamp(JsonGetDouble(args, "think_speed", thinkSpeed), 0.05, 1.0);
		if (args.contains("combat_speed") && args["combat_speed"].is_number())
			combatSpeed = std::clamp(JsonGetDouble(args, "combat_speed", combatSpeed), 0.5, 5.0);
		if (args.contains("safe_speed") && args["safe_speed"].is_number())
			safeSpeed = std::clamp(JsonGetDouble(args, "safe_speed", safeSpeed), 1.0, 20.0);
		if (args.contains("max_speed") && args["max_speed"].is_number())
			maxSpeed = std::clamp(JsonGetDouble(args, "max_speed", maxSpeed), 0.25, 20.0);
		if (args.contains("auto_collect") && args["auto_collect"].is_boolean() && args["auto_collect"].get<bool>())
			app->mAutoCollect = true;
		if (args.contains("safety_brake_game_sec") && args["safety_brake_game_sec"].is_number())
		{
			double brakeSec = std::clamp(JsonGetDouble(args, "safety_brake_game_sec", slowMoMaxGameTicks / 100.0), 0.5, 10.0);
			slowMoMaxGameTicks = static_cast<int>(std::llround(brakeSec * 100.0));
		}

		if (speedMode == SpeedMode::Fixed)
		{
			aiPaused = false;
			aiSlowMo = false;
			slowMoSafetyBraked = false;
			slowMoEmergencyFrozen = false;
			ApplyAiAudioPause(app, false);
			targetSpeed = std::clamp(fixedSpeed, 0.1, maxSpeed);
		}
		json res = BuildStatusJson(app, GetSpeedTelemetry());
		res["think_speed"] = thinkSpeed;
		res["combat_speed"] = combatSpeed;
		res["safe_speed"] = safeSpeed;
		res["flow_auto_collect"] = app->mAutoCollect;
		res["safety_brake_game_sec"] = slowMoMaxGameTicks / 100.0;
		return MakeToolTextResult(res);
	}


	if (name == "pvz_pause")
	{
		if (activeAdvance) FinishAdvanceJob(app, "interrupted_by_pause");
		aiControlActive = true;
		aiPaused = true;
		aiSlowMo = false;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		currentSpeed = 0.0;
		targetSpeed = 0.0;
		tickAccumulator = 0.0;
		ApplyAiAudioPause(app, JsonGetBool(args, "pause_audio", false));
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
		json res = BuildStatusJson(app, GetSpeedTelemetry());
		res["message"] = "Game simulation hard-frozen (0x) for AI thinking.";
		return MakeToolTextResult(res);
	}

	if (name == "pvz_resume")
	{
		if (activeAdvance) FinishAdvanceJob(app, "interrupted_by_resume");
		aiPaused = false;
		aiSlowMo = false;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		slowMoElapsedTicks = 0;
		ApplyAiAudioPause(app, false);
		if (app->mBoard && app->mBoard->mPaused) app->mBoard->Pause(false);
		json res = BuildStatusJson(app, GetSpeedTelemetry());
		res["message"] = "Game simulation resumed.";
		return MakeToolTextResult(res);
	}


	return ExecuteGameplayToolSync(app, name, args);
}

McpServer::Impl::json McpServer::Impl::HandleAdvanceTool(LawnApp* app, const json& args)
{
	double seconds = std::clamp(JsonGetDouble(args, "seconds", 10.0), 0.01, 60.0);
	int ticks = (args.contains("ticks") && args["ticks"].is_number_integer())
		? static_cast<int>(std::clamp<int64_t>(args["ticks"].get<int64_t>(), 1, 6000))
		: std::max(1, static_cast<int>(std::llround(seconds * 100.0)));
	bool hasExplicitSpeed = args.contains("speed") && args["speed"].is_number();
	double explicitSpeedVal = hasExplicitSpeed ? std::clamp(JsonGetDouble(args, "speed", 2.0), 0.25, 20.0) : 2.0;
	bool hasAutoSpeedArg = args.contains("auto_speed") && args["auto_speed"].is_boolean();
	bool autoSpeedArg = hasAutoSpeedArg ? args["auto_speed"].get<bool>() : true;
	bool hasAutoCollectArg = args.contains("auto_collect") && args["auto_collect"].is_boolean();
	bool autoCollect = hasAutoCollectArg ? args["auto_collect"].get<bool>() : true;
	ObserveMode observeMode = ParseObserveMode(JsonGetString(args, "observe_mode", "full"), ObserveMode::Full);
	bool includeAscii = JsonGetBool(args, "include_ascii", true);

	std::optional<IdleMode> explicitIdleMode;
	if (args.contains("idle_mode") && args["idle_mode"].is_string())
	{
		std::string im = NormalizeKey(args["idle_mode"].get<std::string>());
		if (im == "slowmo" || im == "bullettime" || im == "slow") explicitIdleMode = IdleMode::SlowMo;
		else if (im == "pause" || im == "freeze") explicitIdleMode = IdleMode::Pause;
		else if (im == "run" || im == "resume" || im == "none") explicitIdleMode = IdleMode::Run;
	}
	else if (args.contains("stay_paused") && args["stay_paused"].is_boolean() && !args["stay_paused"].get<bool>())
	{
		explicitIdleMode = IdleMode::Run;
	}

	bool stopZombieSpawned = false;
	std::vector<ZombieType> stopZombieTypes;
	int stopZombieCol = -1;
	bool stopWaveChanged = false;
	bool stopCobReady = false;
	bool stopMowerTriggered = false;
	int stopSun = -1;
	SeedBankQuery stopSeedQuery;
	int stopSeedSlot = -1;
	bool stopPlantDamaged = false;
	bool stopSeedChooserReady = false;
	bool stopSceneChanged = true;
	bool stopBossBallSpawned = false;
	bool stopBossHeadDown = false;
	bool stopConveyorReady = false;
	SeedType stopConveyorSeed = SeedType::SEED_NONE;
	int stopPlantHpBelowPct = -1;
	SeedType stopPlantHpFilter = SeedType::SEED_NONE;
	bool stopLevelComplete = false;

	auto addUniqueZombieType = [&stopZombieTypes](ZombieType zt) {
		if (zt == ZombieType::ZOMBIE_INVALID) return;
		if (std::find(stopZombieTypes.begin(), stopZombieTypes.end(), zt) == stopZombieTypes.end())
			stopZombieTypes.push_back(zt);
	};

	if (args.contains("stop_on") && args["stop_on"].is_object())
	{
		const json& so = args["stop_on"];
		stopZombieSpawned = JsonGetBool(so, "zombie_spawned", false);
		int64_t zcol64 = JsonGetInt64(so, "zombie_crossed_col", -1);
		stopZombieCol = (zcol64 >= 0 && zcol64 <= 8) ? static_cast<int>(zcol64) : -1;
		stopWaveChanged = JsonGetBool(so, "wave_changed", false);
		stopCobReady = JsonGetBool(so, "cob_ready", false);
		stopMowerTriggered = JsonGetBool(so, "mower_triggered", false);
		int64_t sun64 = JsonGetInt64(so, "sun_at_least", -1);
		stopSun = (sun64 >= 0) ? static_cast<int>(std::min<int64_t>(sun64, 99990)) : -1;
		stopPlantDamaged = JsonGetBool(so, "plant_damaged", false);
		stopSeedChooserReady = JsonGetBool(so, "seed_chooser_ready", false);
		stopSceneChanged = JsonGetBool(so, "scene_changed", true);
		stopBossBallSpawned = JsonGetBool(so, "boss_ball_spawned", false);
		stopBossHeadDown = JsonGetBool(so, "boss_head_down", false);
		stopConveyorReady = JsonGetBool(so, "conveyor_ready", false);
		if (so.contains("conveyor_seed"))
		{
			stopConveyorSeed = ParseSeedType(so["conveyor_seed"]);
			if (stopConveyorSeed != SeedType::SEED_NONE)
				stopConveyorReady = true;
		}
		int64_t hpPct64 = JsonGetInt64(so, "plant_hp_below_pct", -1);
		if (hpPct64 >= 1 && hpPct64 <= 99)
			stopPlantHpBelowPct = static_cast<int>(hpPct64);
		if (so.contains("plant_hp_filter") && so["plant_hp_filter"].is_string())
		{
			std::string f = NormalizeKey(so["plant_hp_filter"].get<std::string>());
			if (!f.empty() && f != "any" && f != "all")
				stopPlantHpFilter = ParseSeedType(so["plant_hp_filter"]);
		}
		stopLevelComplete = JsonGetBool(so, "level_complete", false);
		if (so.contains("zombie_type_spawned"))
		{
			const json& zts = so["zombie_type_spawned"];
			if (zts.is_string())
			{
				addUniqueZombieType(ParseZombieType(zts));
			}
			else if (zts.is_array())
			{
				size_t limit = std::min<size_t>(zts.size(), 64);
				for (size_t i = 0; i < limit; ++i)
					addUniqueZombieType(ParseZombieType(zts[i]));
			}
		}
		if (so.contains("seed_ready"))
		{
			const json& sr = so["seed_ready"];
			if (sr.is_number_integer())
			{
				int64_t s64 = sr.get<int64_t>();
				if (s64 >= 0 && s64 < SEEDBANK_MAX) stopSeedSlot = static_cast<int>(s64);
			}
			else if (sr.is_string())
			{
				std::string s = sr.get<std::string>();
				int parsedSlot = -1;
				if (ParseStrictInt(s, parsedSlot) && parsedSlot >= 0 && parsedSlot < SEEDBANK_MAX)
					stopSeedSlot = parsedSlot;
				else
					stopSeedQuery = ParseSeedBankQuery(sr);
			}
		}
	}

	struct SetupResult
	{
		std::future<json> doneFut;
		double minEffectiveSpeed = 1.0;
		uint64_t jobId = 0;
		std::string error;
	};

	auto setupProm = std::make_shared<std::promise<SetupResult>>();
	auto setupFut = setupProm->get_future();

	{
		std::scoped_lock lk(queueMutex);
		if (shuttingDown)
			return MakeToolError("game shutting down");
		mainTasks.push(MainTask{
			[=, this]() {
				if (activeAdvance) FinishAdvanceJob(app, "superseded");
				if (app->GetDialogCount() > 0)
				{
					SetupResult sr;
					sr.error = "Cannot advance while an in-game modal dialog is open; close it first.";
					try { setupProm->set_value(std::move(sr)); } catch (...) {}
					return;
				}
				aiControlActive = true;
				auto job = std::make_unique<AdvanceJob>();
				job->id = nextAdvanceId++;
				job->remainingTicks = ticks;
				if (hasAutoSpeedArg)
					job->useAutoSpeed = autoSpeedArg;
				else
					job->useAutoSpeed = (!hasExplicitSpeed && speedMode == SpeedMode::Flow);
				job->explicitSpeed = hasExplicitSpeed ? explicitSpeedVal : (speedMode == SpeedMode::Fixed ? fixedSpeed : 2.0);
				job->autoCollect = autoCollect;
				if (explicitIdleMode.has_value())
					job->idleMode = *explicitIdleMode;
				else
					job->idleMode = (speedMode == SpeedMode::StepPause) ? IdleMode::Pause : IdleMode::SlowMo;
				job->stopOnZombieSpawned = stopZombieSpawned;
				job->stopOnZombieTypes = stopZombieTypes;
				job->stopOnZombieCrossedCol = stopZombieCol;
				job->stopOnWaveChanged = stopWaveChanged;
				job->stopOnCobReady = stopCobReady;
				job->stopOnMowerTriggered = stopMowerTriggered;
				job->stopOnSunAtLeast = stopSun;
				job->stopOnSeedQuery = stopSeedQuery;
				job->stopOnSeedSlot = stopSeedSlot;
				job->stopOnPlantDamaged = stopPlantDamaged;
				job->stopOnSeedChooserReady = stopSeedChooserReady;
				job->stopOnSceneChanged = stopSceneChanged;
				job->observeMode = observeMode;
				job->includeAscii = includeAscii;
				job->stopOnBossBallSpawned = stopBossBallSpawned;
				job->initialBossBallActive = IsBossBallActive(app->mBoard);
				job->stopOnBossHeadDown = stopBossHeadDown;
				job->initialBossHeadVulnerable = IsBossHeadVulnerable(app->mBoard);
				job->stopOnConveyorReady = stopConveyorReady;
				job->stopOnConveyorSeed = stopConveyorSeed;
				job->initialConveyorCount = CountConveyorPackets(app->mBoard, stopConveyorSeed);
				job->stopOnPlantHpBelowPct = stopPlantHpBelowPct;
				job->stopOnPlantHpFilter = stopPlantHpFilter;
				if (stopPlantHpBelowPct > 0 && app->mBoard)
				{
					for (Plant* p : app->mBoard->mPlants)
					{
						if (p->mDead || p->mSquished || p->mPlantMaxHealth <= 0) continue;
						if (stopPlantHpFilter != SeedType::SEED_NONE && p->mSeedType != stopPlantHpFilter) continue;
						int pct = (std::max(0, p->mPlantHealth) * 100) / p->mPlantMaxHealth;
						if (pct <= stopPlantHpBelowPct)
							job->initialLowHpPlants.insert(static_cast<uint32_t>(app->mBoard->mPlants.DataArrayGetID(p)));
					}
				}
				job->stopOnLevelComplete = stopLevelComplete;
				job->initialLevelEnding = IsLevelEnding(app->mBoard);
				job->initialScene = app->mGameScene;
				job->initialZombieCount = CountLiveEnemyZombies(app->mBoard);
				for (ZombieType zt : stopZombieTypes)
					job->initialZombieTypeCounts.push_back(CountLiveZombiesOfType(app->mBoard, zt));
				job->initialWave = app->mBoard ? app->mBoard->mCurrentWave : 0;
				job->initialReadyCobs = CountReadyCobs(app->mBoard);
				job->initialTriggeredMowers = CountTriggeredMowers(app->mBoard);
				job->initialPlantHp = TotalPlantHealth(app->mBoard);

				double minEff = job->useAutoSpeed
					? std::min({1.0, combatSpeed, safeSpeed, maxSpeed})
					: std::min(job->explicitSpeed, maxSpeed);
				minEff = std::max(0.1, minEff);

				SetupResult sr;
				sr.doneFut = job->promise.get_future();
				sr.minEffectiveSpeed = minEff;
				sr.jobId = job->id;

				aiPaused = false;
				aiSlowMo = false;
				slowMoSafetyBraked = false;
				slowMoEmergencyFrozen = false;
				slowMoElapsedTicks = 0;
				ApplyAiAudioPause(app, false);
				if (app->mBoard && app->mBoard->mPaused) app->mBoard->Pause(false);

				activeAdvance = std::move(job);
				try { setupProm->set_value(std::move(sr)); } catch (...) {}
			},
			[setupProm]() {
				SetupResult sr;
				sr.error = "game shutting down";
				try { setupProm->set_value(std::move(sr)); } catch (...) {}
			}
		});
	}

	if (setupFut.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
		return MakeToolError("Timed out scheduling advance job on main thread.");

	SetupResult sr;
	try { sr = setupFut.get(); }
	catch (...) { return MakeToolError("game shutting down"); }
	if (!sr.error.empty())
		return MakeToolError(sr.error);

	double waitSec = (ticks / 100.0) / std::max(0.1, sr.minEffectiveSpeed);
	int maxWaitMs = std::clamp(static_cast<int>(std::llround(waitSec * 1400.0)) + 10000, 15000, 180000);
	if (sr.doneFut.wait_for(std::chrono::milliseconds(maxWaitMs)) != std::future_status::ready)
	{
		uint64_t cancelId = sr.jobId;
		std::scoped_lock lk(queueMutex);
		if (!shuttingDown)
		{
			mainTasks.push(MainTask{
				[this, app, cancelId]() {
					if (activeAdvance && activeAdvance->id == cancelId)
						FinishAdvanceJob(app, "timed_out");
				},
				nullptr
			});
		}
		return MakeToolError("Timed out waiting for game simulation to advance.");
	}
	try { return sr.doneFut.get(); }
	catch (...) { return MakeToolError("game shutting down"); }
}

McpServer::Impl::json McpServer::Impl::HandleScreenshotTool(LawnApp* app, const json& args)
{
	int64_t maxW64 = JsonGetInt64(args, "max_width", 800);
	int maxW = static_cast<int>(std::clamp<int64_t>(maxW64, 160, 1600));
	std::future<json> fut;
	uint64_t myGen = 0;
	{
		std::scoped_lock lk(queueMutex);
		if (shuttingDown)
			return MakeToolError("game shutting down");
	}
	{
		std::scoped_lock lk(shotMutex);
		if (hasPendingShot.load())
			return MakeToolError("Another screenshot capture is already in progress.");
		shotMaxWidth = maxW;
		myGen = ++shotGeneration;
		shotPromise.emplace();
		fut = shotPromise->get_future();
		hasPendingShot.store(true);
	}

	{
		std::scoped_lock lk(queueMutex);
		if (shuttingDown)
		{
			std::scoped_lock slk(shotMutex);
			if (shotGeneration == myGen)
			{
				hasPendingShot.store(false);
				shotPromise.reset();
			}
			return MakeToolError("game shutting down");
		}
		mainTasks.push(MainTask{
			[app]() {
				if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
			},
			nullptr
		});
	}

	if (fut.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
	{
		std::scoped_lock lk(shotMutex);
		if (shotGeneration == myGen)
		{
			hasPendingShot.store(false);
			shotPromise.reset();
		}
		return MakeToolError("Timed out waiting for framebuffer screenshot (window may be minimized).");
	}
	try { return fut.get(); }
	catch (...) { return MakeToolError("game shutting down"); }
}



void McpServer::Impl::OnFramebufferCaptured(const uint8_t* theRgbData, int theWidth, int theHeight)
{
	std::shared_ptr<std::promise<json>> prom;
	int maxW = 800;
	{
		std::scoped_lock lk(shotMutex);
		if (!hasPendingShot.exchange(false)) return;
		maxW = shotMaxWidth;
		if (shotPromise.has_value())
		{
			prom = std::make_shared<std::promise<json>>(std::move(*shotPromise));
			shotPromise.reset();
		}
	}
	if (!prom) return;

	if (!theRgbData || theWidth <= 0 || theHeight <= 0)
	{
		prom->set_value(MakeToolError("Invalid framebuffer dimensions for screenshot."));
		return;
	}

	// Copy raw RGB off the render thread immediately (<1ms), then scale + PNG + Base64 on a background thread
	// so screenshots never stall main-thread frame pacing.
	const size_t byteCount = static_cast<size_t>(theWidth) * static_cast<size_t>(theHeight) * 3;
	std::vector<uint8_t> rgbCopy(theRgbData, theRgbData + byteCount);

	std::thread([rgb = std::move(rgbCopy), theWidth, theHeight, maxW, prom = std::move(prom)]() mutable {
		std::vector<uint8_t> pngBytes;
		int outW = 0, outH = 0;
		if (!EncodeRgbToPng(rgb.data(), theWidth, theHeight, maxW, pngBytes, outW, outH))
		{
			try { prom->set_value(MakeToolError("Failed to encode framebuffer screenshot to PNG.")); } catch (...) {}
			return;
		}
		try
		{
			prom->set_value({
				{"content", json::array({
					{{"type", "image"}, {"data", Base64Encode(pngBytes.data(), pngBytes.size())}, {"mimeType", "image/png"}},
					{{"type", "text"}, {"text", "Captured " + std::to_string(outW) + "x" + std::to_string(outH) + " PNG (" + std::to_string(pngBytes.size()) + " bytes)"}}
				})},
				{"isError", false}
			});
		}
		catch (...) {}
	}).detach();
}

#endif // PVZP_ENABLE_MCP
