/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../PvzpFoley.h"
#include "../../GameConstants.h"
#include "../../LawnApp.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Challenge.h"
#include "../../Lawn/CursorObject.h"
#include "../../Lawn/Cutscene.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/System/PlayerInfo.h"
#include "../../Lawn/Widget/GameSelector.h"
#include "../../Lawn/Widget/SeedChooserScreen.h"
#include "../../Lawn/Widget/TitleScreen.h"
#include "widget/WidgetManager.h"

#include <algorithm>
#include <cmath>

using namespace pvzp::mcp;

McpServer::Impl::json McpServer::Impl::ExecuteGameplayToolSync(LawnApp* app, const std::string& name, const json& args)
{
	if (name == "pvz_batch_actions")
	{
		if (!args.contains("actions") || !args["actions"].is_array())
			return MakeToolError("'actions' must be an array of action objects.");
		constexpr size_t kMaxBatchActions = 64;
		if (args["actions"].size() > kMaxBatchActions)
			return MakeToolError("Too many batch actions (max 64 per call).");
		bool stopOnError = JsonGetBool(args, "stop_on_error", false);
		json results = json::array();
		int succeeded = 0;
		int failed = 0;

		for (size_t i = 0; i < args["actions"].size(); ++i)
		{
			const json& act = args["actions"][i];
			if (!act.is_object())
			{
				++failed;
				results.push_back({{"index", i}, {"ok", false}, {"error", "action must be an object"}});
				if (stopOnError) break;
				continue;
			}
			std::string actName = act.value("action", std::string());
			std::string toolName;
			if (actName == "place_plant" || actName == "pvz_place_plant") toolName = "pvz_place_plant";
			else if (actName == "shovel" || actName == "pvz_shovel") toolName = "pvz_shovel";
			else if (actName == "fire_cob" || actName == "pvz_fire_cob") toolName = "pvz_fire_cob";
			else if (actName == "collect" || actName == "pvz_collect") toolName = "pvz_collect";
			else
			{
				++failed;
				results.push_back({{"index", i}, {"action", actName}, {"ok", false}, {"error", "unsupported batch action (use place_plant, shovel, fire_cob, or collect)"}});
				if (stopOnError) break;
				continue;
			}

			json r = ExecuteToolSync(app, toolName, act);
			bool isErr = r.value("isError", false);
			json parsedPayload = json::object();
			if (r.contains("content") && r["content"].is_array() && !r["content"].empty() && r["content"][0].contains("text"))
			{
				try { parsedPayload = json::parse(r["content"][0]["text"].get<std::string>()); }
				catch (...) { parsedPayload = {{"raw", r["content"][0]["text"]}}; }
			}
			parsedPayload.erase("ascii_board");
			if (isErr) ++failed; else ++succeeded;
			results.push_back({{"index", i}, {"action", actName}, {"ok", !isErr}, {"result", std::move(parsedPayload)}});
			if (isErr && stopOnError) break;
		}

		json summary = {
			{"succeeded", succeeded},
			{"failed", failed},
			{"results", std::move(results)}
		};
		if (app->mBoard)
		{
			summary["sun_remaining"] = app->mBoard->mSunMoney;
			summary["ascii_board"] = BuildAsciiBoard(app->mBoard);
		}
		return MakeToolTextResult(summary, failed > 0 && succeeded == 0);
	}


	if (name == "pvz_start_level")
	{
		if (activeAdvance) FinishAdvanceJob(app, "interrupted_by_start_level");
		if (!app->mLoadingThreadCompleted)
			return MakeToolError("Game resources are still loading; wait a moment and retry.");

		std::string mode = JsonGetString(args, "mode", "adventure");
		bool autoPause = JsonGetBool(args, "auto_pause", true);

		auto killAllScreens = [app]() {
			if (app->mTitleScreen) app->LoadingCompleted();
			if (app->mCreditScreen) app->KillCreditScreen();
			if (app->mAwardScreen) app->KillAwardScreen();
			if (app->mChallengeScreen) app->KillChallengeScreen();
			app->KillStoreScreen();
			if (app->mGameSelector) app->KillGameSelector();
			if (app->mBoard) app->KillBoard();
		};

		if (mode == "main_menu")
		{
			killAllScreens();
			app->DoBackToMain();
			aiControlActive = false;
			aiPaused = false;
			aiSlowMo = false;
			slowMoSafetyBraked = false;
			slowMoEmergencyFrozen = false;
			gearHoldTicks = 0;
			gearDirection = 0;
			currentSpeed = 1.0;
			targetSpeed = 1.0;
			tickAccumulator = 0.0;
			ApplyAiAudioPause(app, false);
			return MakeToolTextResult(BuildStatusJson(app, GetSpeedTelemetry()));
		}

		if (!app->mPlayerInfo)
			return MakeToolError("No player profile loaded yet; create or select a user profile first.");

		if (mode == "restart")
		{
			if (!app->mBoard) return MakeToolError("No active level to restart.");
			GameMode gm = app->mGameMode;
			killAllScreens();
			app->PreNewGame(gm, false);
		}
		else
		{
			GameMode targetMode = GameMode::GAMEMODE_ADVENTURE;
			bool isExplicitMode = false;
			if (args.contains("game_mode"))
			{
				if (!args["game_mode"].is_number_integer())
					return MakeToolError("'game_mode' must be an integer.");
				int64_t gmVal = args["game_mode"].get<int64_t>();
				if (gmVal < 0 || gmVal >= static_cast<int64_t>(GameMode::NUM_GAME_MODES))
					return MakeToolError("Invalid game_mode: out of range.");
				targetMode = static_cast<GameMode>(gmVal);
				isExplicitMode = true;
			}
			if (!isExplicitMode)
			{
				if (mode == "adventure") targetMode = GameMode::GAMEMODE_ADVENTURE;
				else if (mode == "zen_garden") targetMode = GameMode::GAMEMODE_CHALLENGE_ZEN_GARDEN;
				else if (mode == "survival_endless" || mode == "survival_pool_endless" || mode == "pool_endless")
					targetMode = GameMode::GAMEMODE_SURVIVAL_ENDLESS_STAGE_3;
				else if (mode == "survival_day_endless") targetMode = GameMode::GAMEMODE_SURVIVAL_ENDLESS_STAGE_1;
				else if (mode == "survival_night_endless") targetMode = GameMode::GAMEMODE_SURVIVAL_ENDLESS_STAGE_2;
				else if (mode == "survival_fog_endless") targetMode = GameMode::GAMEMODE_SURVIVAL_ENDLESS_STAGE_4;
				else if (mode == "survival_roof_endless") targetMode = GameMode::GAMEMODE_SURVIVAL_ENDLESS_STAGE_5;
				else if (mode == "survival_day") targetMode = GameMode::GAMEMODE_SURVIVAL_NORMAL_STAGE_1;
				else if (mode == "survival_night") targetMode = GameMode::GAMEMODE_SURVIVAL_NORMAL_STAGE_2;
				else if (mode == "survival_pool") targetMode = GameMode::GAMEMODE_SURVIVAL_NORMAL_STAGE_3;
				else if (mode == "survival_fog") targetMode = GameMode::GAMEMODE_SURVIVAL_NORMAL_STAGE_4;
				else if (mode == "survival_roof") targetMode = GameMode::GAMEMODE_SURVIVAL_NORMAL_STAGE_5;
				else if (mode == "survival_day_hard") targetMode = GameMode::GAMEMODE_SURVIVAL_HARD_STAGE_1;
				else if (mode == "survival_night_hard") targetMode = GameMode::GAMEMODE_SURVIVAL_HARD_STAGE_2;
				else if (mode == "survival_pool_hard") targetMode = GameMode::GAMEMODE_SURVIVAL_HARD_STAGE_3;
				else if (mode == "survival_fog_hard") targetMode = GameMode::GAMEMODE_SURVIVAL_HARD_STAGE_4;
				else if (mode == "survival_roof_hard") targetMode = GameMode::GAMEMODE_SURVIVAL_HARD_STAGE_5;
				else return MakeToolError("Unknown mode '" + mode + "'.");
			}

			bool hasExplicitLevel = (targetMode == GameMode::GAMEMODE_ADVENTURE &&
				args.contains("level") && args["level"].is_number_integer());
			bool loadSaved = JsonGetBool(args, "load_saved", !hasExplicitLevel);
			if (hasExplicitLevel)
			{
				int64_t lvl = std::clamp<int64_t>(args["level"].get<int64_t>(), 1, 50);
				app->mPlayerInfo->SetLevel(static_cast<int>(lvl));
			}

			killAllScreens();
			app->PreNewGame(targetMode, loadSaved);
		}

		aiControlActive = true;
		aiPaused = autoPause;
		aiSlowMo = false;
		slowMoSafetyBraked = false;
		slowMoEmergencyFrozen = false;
		gearHoldTicks = 0;
		gearDirection = 0;
		currentSpeed = aiPaused ? 0.0 : 1.0;
		targetSpeed = currentSpeed;
		tickAccumulator = 0.0;
		reflex.plantQueue.clear();
		pendingReflexEvents.clear();
		observeBaseline.valid = false;
		ApplyAiAudioPause(app, false);
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
		return MakeToolTextResult(BuildObserveJson(app, GetSpeedTelemetry(), true, ObserveMode::Full, &observeBaseline));
	}

	if (name == "pvz_select_seeds")
	{
		if (!IsSeedChooserActive(app))
			return MakeToolError("Seed Chooser is not currently active/ready. If entering a level, advance with stop_on: {\"seed_chooser_ready\": true} first.");
		if (!args.contains("seeds") || !args["seeds"].is_array())
			return MakeToolError("'seeds' must be an array of seed names or IDs.");
		if (args["seeds"].size() > 64)
			return MakeToolError("Too many seed entries (max 64).");

		SeedChooserScreen* sc = app->mSeedChooserScreen.get();
		bool clearExisting = JsonGetBool(args, "clear_existing", true);
		bool startBattle = JsonGetBool(args, "start_battle", true);

		for (int i = 0; i < NUM_SEEDS_IN_CHOOSER; ++i)
			sc->LandFlyingSeed(sc->mChosenSeeds[i]);

		if (clearExisting)
		{
			int kept = 0;
			for (int i = 0; i < NUM_SEEDS_IN_CHOOSER; ++i)
			{
				ChosenSeed& cs = sc->mChosenSeeds[i];
				if (cs.mSeedState == ChosenSeedState::SEED_IN_BANK && !cs.mCrazyDavePicked)
				{
					if (i == SeedType::SEED_IMITATER)
					{
						cs.mSeedState = ChosenSeedState::SEED_PACKET_HIDDEN;
						cs.mImitaterType = SeedType::SEED_NONE;
					}
					else
					{
						cs.mSeedState = ChosenSeedState::SEED_IN_CHOOSER;
					}
					cs.mSeedIndexInBank = 0;
					sc->GetSeedPositionInChooser(i, cs.mX, cs.mY);
					cs.mStartX = cs.mEndX = cs.mX;
					cs.mStartY = cs.mEndY = cs.mY;
				}
				else if (cs.mSeedState == ChosenSeedState::SEED_IN_BANK)
				{
					++kept;
				}
			}
			sc->mSeedsInBank = kept;
			sc->mSeedsInFlight = 0;
			sc->UpdateImitaterButton();
		}

		int maxSlots = app->mBoard->mSeedBank->mNumPackets;
		json picked = json::array();
		json skipped = json::array();

		for (const auto& item : args["seeds"])
		{
			if (sc->mSeedsInBank >= maxSlots) break;

			// Support "imitater:<target_seed>" syntax
			if (item.is_string())
			{
				std::string rawStr = item.get<std::string>();
				size_t colon = rawStr.find(':');
				if (colon != std::string::npos)
				{
					std::string prefix = NormalizeKey(rawStr.substr(0, colon));
					if (prefix == "imitater" || prefix == "imi")
					{
						if (!app->HasSeedType(SeedType::SEED_IMITATER))
						{
							skipped.push_back("unavailable:imitater");
							continue;
						}
						ChosenSeed& ics = sc->mChosenSeeds[SeedType::SEED_IMITATER];
						if (ics.mSeedState == ChosenSeedState::SEED_IN_BANK)
						{
							skipped.push_back("already_picked:imitater");
							continue;
						}
						SeedType targetSt = ParseSeedType(json(rawStr.substr(colon + 1)));
						if (targetSt == SeedType::SEED_NONE || targetSt >= SeedType::SEED_GATLINGPEA || targetSt == SeedType::SEED_IMITATER)
						{
							skipped.push_back("invalid_imitater_target:" + rawStr);
							continue;
						}
						if (!app->HasSeedType(targetSt) || sc->SeedNotAllowedToPick(targetSt))
						{
							skipped.push_back("unavailable_imitater_target:" + SeedCanonicalName(targetSt));
							continue;
						}
						ics.mImitaterType = targetSt;
						ics.mTimeStartMotion = 0;
						ics.mTimeEndMotion = 0;
						ics.mStartX = ics.mX;
						ics.mStartY = ics.mY;
						sc->GetSeedPositionInBank(sc->mSeedsInBank, ics.mEndX, ics.mEndY);
						ics.mX = ics.mEndX;
						ics.mY = ics.mEndY;
						ics.mSeedState = ChosenSeedState::SEED_IN_BANK;
						ics.mSeedIndexInBank = sc->mSeedsInBank;
						sc->mSeedsInBank++;
						sc->UpdateImitaterButton();
						picked.push_back("imitater:" + SeedCanonicalName(targetSt));
						continue;
					}
				}
			}

			SeedType st = ParseSeedType(item);
			if (st == SeedType::SEED_NONE || st >= NUM_SEEDS_IN_CHOOSER)
			{
				skipped.push_back("unknown:" + (item.is_string() ? item.get<std::string>() : item.dump()));
				continue;
			}
			if (st == SeedType::SEED_IMITATER)
			{
				skipped.push_back("specify_imitater_target_like_imitater:pumpkin");
				continue;
			}
			if (!app->HasSeedType(st) || sc->SeedNotAllowedToPick(st))
			{
				skipped.push_back("unavailable:" + SeedCanonicalName(st));
				continue;
			}
			ChosenSeed& cs = sc->mChosenSeeds[st];
			if (cs.mSeedState != ChosenSeedState::SEED_IN_CHOOSER)
			{
				skipped.push_back("already_picked:" + SeedCanonicalName(st));
				continue;
			}
			cs.mTimeStartMotion = 0;
			cs.mTimeEndMotion = 0;
			cs.mStartX = cs.mX;
			cs.mStartY = cs.mY;
			sc->GetSeedPositionInBank(sc->mSeedsInBank, cs.mEndX, cs.mEndY);
			cs.mX = cs.mEndX;
			cs.mY = cs.mEndY;
			cs.mSeedState = ChosenSeedState::SEED_IN_BANK;
			cs.mSeedIndexInBank = sc->mSeedsInBank;
			sc->mSeedsInBank++;
			picked.push_back(SeedCanonicalName(st));
		}

		sc->EnableStartButton(sc->mSeedsInBank >= maxSlots);

		bool started = false;
		if (startBattle && sc->mSeedsInBank >= maxSlots)
		{
			if (app->mBoard->mSeedBank && app->mBoard->mSeedBank->mY < 0)
				app->mBoard->mSeedBank->Move(SEED_BANK_OFFSET_X, 0);
			sc->CloseSeedChooser();
			started = true;
		}

		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
		return MakeToolTextResult({
			{"picked", std::move(picked)},
			{"skipped", std::move(skipped)},
			{"selected_count", sc ? sc->mSeedsInBank : maxSlots},
			{"slots_needed", maxSlots},
			{"battle_started", started},
			{"state", BuildStatusJson(app, GetSpeedTelemetry())}
		});
	}

	if (name == "pvz_can_place" || name == "pvz_place_plant")
	{
		TouchAiActivity();
		Board* b = app->mBoard;
		if (!b || !b->mSeedBank) return MakeToolError("No active board.");
		if (app->mGameScene != GameScenes::SCENE_PLAYING)
			return MakeToolError("Cannot place plants outside playing scene (current: " + SceneName(app->mGameScene) + ").");
		if (b->mPaused)
			return MakeToolError("Board is paused by in-game menu; call pvz_resume or close the pause dialog first.");

		int64_t row64 = JsonGetInt64(args, "row", -1);
		int64_t col64 = JsonGetInt64(args, "col", -1);
		const int maxRows = NumBoardRows(b);
		if (row64 < 0 || row64 >= maxRows || col64 < 0 || col64 >= 9)
			return MakeToolError("Invalid coordinates: row must be 0.." + std::to_string(maxRows - 1) + ", col must be 0..8.");
		int row = static_cast<int>(row64);
		int col = static_cast<int>(col64);

		int slot = -1;
		SeedType requestedSeed = SeedType::SEED_NONE;
		std::string requestedLabel;
		if (args.contains("slot") && args["slot"].is_number_integer())
		{
			int64_t slot64 = args["slot"].get<int64_t>();
			if (slot64 < 0 || slot64 >= b->mSeedBank->mNumPackets || slot64 >= SEEDBANK_MAX)
				return MakeToolError("Invalid seed bank slot index.");
			slot = static_cast<int>(slot64);
			requestedSeed = b->mSeedBank->mSeedPackets[slot].mPacketType;
			requestedLabel = SeedCanonicalName(requestedSeed);
		}
		else if (args.contains("seed"))
		{
			SeedBankQuery q = ParseSeedBankQuery(args["seed"]);
			if (!q.valid)
				return MakeToolError("Unknown seed name: " + args["seed"].dump());
			requestedSeed = q.imitaterOnly && q.targetSeed == SeedType::SEED_NONE
				? SeedType::SEED_IMITATER : q.targetSeed;
			requestedLabel = args["seed"].is_string() ? args["seed"].get<std::string>() : SeedCanonicalName(requestedSeed);
			slot = FindSeedSlotInBank(b, q, true);
		}
		else
		{
			return MakeToolError("Specify either 'slot' (0-based) or 'seed' name.");
		}

		SeedType effectiveSeed = requestedSeed;
		bool hasSlot = (slot >= 0 && slot < b->mSeedBank->mNumPackets && slot < SEEDBANK_MAX);
		bool ready = false;
		bool affordable = false;
		int cost = 0;

		PlantFusionType fusion = PlantFusionType::FUSION_NONE;
		Plant* fusionTarget = nullptr;

		if (hasSlot)
		{
			const SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
			effectiveSeed = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
				? sp.mImitaterType : sp.mPacketType;
			fusionTarget = (effectiveSeed != SeedType::SEED_NONE)
				? b->FindFusionTargetAt(col, row, effectiveSeed, fusion) : nullptr;
			if (b->HasConveyorBeltSeedBank())
			{
				cost = 0;
			}
			else if (fusionTarget)
			{
				cost = b->GetFusionCost(fusion);
			}
			else
			{
				cost = b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
			}
			ready = (sp.mPacketType != SeedType::SEED_NONE && sp.mActive);
			affordable = b->HasConveyorBeltSeedBank() || b->CanTakeSunMoney(cost);
		}

		PlantingReason reason = (effectiveSeed != SeedType::SEED_NONE)
			? b->CanPlantAt(col, row, effectiveSeed)
			: PlantingReason::PLANTING_NOT_HERE;

		if (name == "pvz_can_place")
		{
			json res = {
				{"row", row}, {"col", col}, {"slot", slot},
				{"seed", SeedCanonicalName(effectiveSeed)},
				{"in_seed_bank", hasSlot}, {"ready", ready},
				{"cost", cost}, {"affordable", affordable},
				{"planting_reason", PlantingReasonName(reason)},
				{"can_place", hasSlot && ready && affordable && reason == PlantingReason::PLANTING_OK}
			};
			if (fusionTarget)
				res["fusion"] = Plant::GetFusionCanonicalName(fusion);
			return MakeToolTextResult(res);
		}

		if (!hasSlot) return MakeToolError("Seed '" + requestedLabel + "' is not in the current seed bank.");
		if (!ready) return MakeToolError("Seed slot " + std::to_string(slot) + " (" + SeedCanonicalName(effectiveSeed) + ") is still on cooldown.");
		if (!affordable) return MakeToolError("Not enough sun: need " + std::to_string(cost) + ", have " + std::to_string(b->mSunMoney) + ".");
		if (reason != PlantingReason::PLANTING_OK)
			return MakeToolError("Cannot plant " + SeedCanonicalName(effectiveSeed) + " at (" + std::to_string(row) + "," + std::to_string(col) + "): " + PlantingReasonName(reason));

		b->RefreshSeedPacketFromCursor();
		SeedPacket& sp = b->mSeedBank->mSeedPackets[slot];
		sp.MouseDown(sp.mX + 10, sp.mY + 10, 1);
		if (b->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
		{
			b->RefreshSeedPacketFromCursor();
			return MakeToolError("Failed to pick up seed packet from slot " + std::to_string(slot) + ".");
		}

		b->MouseDownWithPlant(b->GridToPixelX(col, row) + 40, b->GridToPixelY(col, row) + 40, 1);
		b->RefreshSeedPacketFromCursor();
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();

		json res = {
			{"planted", true},
			{"seed", SeedCanonicalName(effectiveSeed)},
			{"slot", slot}, {"row", row}, {"col", col},
			{"sun_remaining", b->mSunMoney},
			{"ascii_board", BuildAsciiBoard(b)}
		};
		if (fusionTarget)
			res["fusion"] = Plant::GetFusionCanonicalName(fusion);
		return MakeToolTextResult(res);
	}

	if (name == "pvz_shovel")
	{
		TouchAiActivity();
		Board* b = app->mBoard;
		if (!b || app->mGameScene != GameScenes::SCENE_PLAYING)
			return MakeToolError("Cannot shovel outside active playing board.");
		if (b->mPaused)
			return MakeToolError("Board is paused by in-game menu; call pvz_resume or close the pause dialog first.");
		if (!b->mShowShovel && !(b->mCutScene && b->mCutScene->IsInShovelTutorial()))
			return MakeToolError("Shovel is not available on this level.");

		int64_t row64 = JsonGetInt64(args, "row", -1);
		int64_t col64 = JsonGetInt64(args, "col", -1);
		const int maxRows = NumBoardRows(b);
		if (row64 < 0 || row64 >= maxRows || col64 < 0 || col64 >= 9)
			return MakeToolError("Invalid grid coordinates.");
		int row = static_cast<int>(row64);
		int col = static_cast<int>(col64);

		const int px = b->GridToPixelX(col, row) + 40;
		const int py = b->GridToPixelY(col, row) + 40;
		b->RefreshSeedPacketFromCursor();
		b->mCursorObject->mCursorType = CursorType::CURSOR_TYPE_SHOVEL;
		Plant* hit = b->ToolHitTest(px, py);
		if (!hit)
		{
			b->ClearCursor();
			return MakeToolError("No shovelable plant at (" + std::to_string(row) + "," + std::to_string(col) + ").");
		}

		std::string removedName = SeedCanonicalName(hit->mSeedType);
		b->MouseDownWithTool(px, py, 1, CursorType::CURSOR_TYPE_SHOVEL);
		b->ClearCursor();
		if (!hit->mDead)
			return MakeToolError("Failed to shovel " + removedName + " at (" + std::to_string(row) + "," + std::to_string(col) + ").");
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();

		return MakeToolTextResult({
			{"shoveled", true}, {"removed", removedName},
			{"row", row}, {"col", col},
			{"ascii_board", BuildAsciiBoard(b)}
		});
	}

	if (name == "pvz_collect")
	{
		Board* b = app->mBoard;
		if (!b) return MakeToolError("No active board.");
		int count = CollectDrops(b, JsonGetBool(args, "sun_only", false), JsonGetBool(args, "include_award", false));
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();
		return MakeToolTextResult({
			{"collected", count},
			{"sun", b->mSunMoney},
			{"sun_pending", b->CountSunBeingCollected()}
		});
	}

	if (name == "pvz_fire_cob")
	{
		TouchAiActivity();
		Board* b = app->mBoard;
		if (!b || app->mGameScene != GameScenes::SCENE_PLAYING)
			return MakeToolError("Cannot fire Cob Cannon outside active playing board.");
		if (b->mPaused)
			return MakeToolError("Board is paused by in-game menu; call pvz_resume or close the pause dialog first.");

		int64_t tRow64 = JsonGetInt64(args, "target_row", -1);
		int64_t tCol64 = JsonGetInt64(args, "target_col", -1);
		const int maxRows = NumBoardRows(b);
		if (tRow64 < 0 || tRow64 >= maxRows || tCol64 < 0 || tCol64 >= 9)
			return MakeToolError("Invalid target coordinates.");
		int tRow = static_cast<int>(tRow64);
		int tCol = static_cast<int>(tCol64);

		int64_t wantRow = JsonGetInt64(args, "cob_row", -1);
		int64_t wantCol = JsonGetInt64(args, "cob_col", -1);

		Plant* cob = nullptr;
		for (Plant* p : b->mPlants)
		{
			if (p->mDead || p->mSquished || p->NotOnGround() ||
				p->mSeedType != SeedType::SEED_COBCANNON || p->mState != PlantState::STATE_COBCANNON_READY)
				continue;
			if (wantRow >= 0 && p->mRow != wantRow) continue;
			if (wantCol >= 0 && p->mPlantCol != wantCol) continue;
			cob = p;
			break;
		}
		if (!cob) return MakeToolError("No ready Cob Cannon found.");

		cob->CobCannonFire(b->GridToPixelX(tCol, tRow) + 40, b->GridToPixelY(tCol, tRow) + 40);
		if (app->mWidgetManager) app->mWidgetManager->MarkAllDirty();

		return MakeToolTextResult({
			{"fired", true},
			{"cob_row", cob->mRow}, {"cob_col", cob->mPlantCol},
			{"target_row", tRow}, {"target_col", tCol}
		});
	}

	if (name == "pvz_click")
	{
		if (!app->mWidgetManager) return MakeToolError("WidgetManager not initialized.");
		int64_t lx64 = JsonGetInt64(args, "x", -1);
		int64_t ly64 = JsonGetInt64(args, "y", -1);
		int maxW = (app->mWidth > 0) ? app->mWidth : BOARD_WIDTH;
		int maxH = (app->mHeight > 0) ? app->mHeight : BOARD_HEIGHT;
		if (lx64 < 0 || lx64 >= maxW || ly64 < 0 || ly64 >= maxH)
			return MakeToolError("Coordinates out of bounds (expected x in 0.." + std::to_string(maxW - 1) + ", y in 0.." + std::to_string(maxH - 1) + ").");
		int lx = static_cast<int>(lx64);
		int ly = static_cast<int>(ly64);
		int btn = JsonGetBool(args, "right_click", false) ? -1 : 1;

		// WidgetManager::MouseMove/Down/Up expect logical coordinates directly (0..mWidth-1, 0..mHeight-1).
		app->mWidgetManager->MouseMove(lx, ly);
		app->mWidgetManager->MouseDown(lx, ly, btn);
		app->mWidgetManager->MouseMove(lx, ly);
		app->mWidgetManager->MouseUp(lx, ly, btn);
		app->mWidgetManager->MarkAllDirty();

		return MakeToolTextResult({
			{"clicked", true}, {"x", lx}, {"y", ly},
			{"state", BuildStatusJson(app, GetSpeedTelemetry())}
		});
	}

	return MakeToolError("Unknown tool: " + name);
}

#endif // PVZP_ENABLE_MCP
