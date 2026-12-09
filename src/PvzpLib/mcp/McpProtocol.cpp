/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../PvzpLog.h"
#include "../../LawnApp.h"

#include <chrono>

namespace pvzp::mcp
{

bool IsKnownToolName(std::string_view name)
{
	static constexpr std::string_view kTools[] = {
		"pvz_status", "pvz_observe", "pvz_almanac", "pvz_screenshot",
		"pvz_pause", "pvz_resume", "pvz_set_speed", "pvz_set_reflexes",
		"pvz_trace", "pvz_advance", "pvz_start_level", "pvz_select_seeds",
		"pvz_can_place", "pvz_place_plant", "pvz_shovel", "pvz_collect",
		"pvz_fire_cob", "pvz_batch_actions", "pvz_click"
	};
	for (auto t : kTools)
		if (t == name) return true;
	return false;
}


json BuildToolsList()
{
	auto prop = [](const char* type, const char* desc) -> json {
		return {{"type", type}, {"description", desc}};
	};
	auto propDef = [](const char* type, const char* desc, json defVal) -> json {
		return {{"type", type}, {"description", desc}, {"default", std::move(defVal)}};
	};
	auto tool = [](const char* name, const char* desc, json props, json req = json::array()) -> json {
		json schema = {{"type", "object"}, {"properties", std::move(props)}};
		if (!req.empty()) schema["required"] = std::move(req);
		return {{"name", name}, {"description", desc}, {"inputSchema", std::move(schema)}};
	};

	return {{"tools", json::array({
		tool("pvz_status",
			"Get a lightweight summary of the current PvZ scene, level, pause/freeze state, sun, wave, and zombie count.",
			json::object()),
		tool("pvz_observe",
			"Inspect the current game state: sun, wave, next wave countdown, level_zombies, ice_trails, seed bank, plants, zombies (with phase, speed_px_per_sec, eta_col0_sec, boss fireball/iceball state), drops, lawn mowers, grid items, seed chooser options, and optional ASCII board. Use mode='compact' or 'diff' in Endless/long runs to cut token size by 60-80%.",
			{
				{"mode", propDef("string", "Detail level: 'full' (default, complete snapshot), 'compact' (plant counts + damaged/special plants + ready/cooling seeds + zombies with ETA), or 'diff' (only changes since last observe/advance, auto-falls back to compact on new level).", "full")},
				{"include_ascii", propDef("boolean", "Include a compact ASCII lawn diagram alongside structured JSON (default true).", true)}
			}),
		tool("pvz_almanac",
			"Query native engine plant/zombie stats (exact sun cost, refresh cooldown, nocturnal/aquatic/upgrade prerequisites, HP/armor) plus verified zombie counter tables and stage/Endless formation coordinate blueprints. Call with default 'summary' during seed selection to get a counter briefing for the current level's zombies.",
			{
				{"category", prop("string", "What to query: 'summary' (default: current level zombie counters + available guides), 'plants', 'zombies', 'counters' (full zombie counter matrix & hard rules), or 'formations' (stage checklists & proven Adventure/Endless coordinate blueprints).")},
				{"name", prop("string", "Optional specific plant or zombie name/alias to inspect (e.g. 'gargantuar', 'balloon', 'winter_melon', 'gloom_shroom').")}
			}),
		tool("pvz_screenshot",
			"Capture the current live PvZ window framebuffer as a PNG image for visual inspection.",
			{{"max_width", prop("integer", "Maximum output PNG width in pixels (default 800).")}}),
		tool("pvz_pause",
			"Hard-freeze PvZ simulation ticks (0x) without opening a blocking pause menu. Prefer Bullet-Time Flow (default slow-mo while thinking) for smooth continuous play; reserve pvz_pause for frame-tight micro emergencies.",
			{{"pause_audio", propDef("boolean", "Also pause game music/SFX while AI-frozen (default false, keeps BGM playing).", false)}}),
		tool("pvz_resume",
			"Exit hard-freeze or bullet-time slow-mo and let the game run continuously at the active speed mode (flow auto-speed or fixed speed).",
			json::object()),
		tool("pvz_set_speed",
			"Configure game pacing and Bullet-Time Flow parameters: 'flow' (default: smoothly shifts between 0.2x bullet-time while AI thinks, 1.0x-1.2x combat, and 3.5x safe fast-forward), 'fixed' (constant multiplier 0.1x-20.0x), or 'step_pause' (hard 0x freeze after each advance).",
			{
				{"mode", prop("string", "Pacing mode: 'flow' (adaptive bullet-time, default), 'fixed' (constant multiplier), or 'step_pause' (hard freeze after advance).")},
				{"speed", prop("number", "Fixed simulation speed multiplier (0.1..20.0). If provided without 'mode', switches to 'fixed' mode.")},
				{"think_speed", prop("number", "Bullet-time speed while waiting for AI decision in 'flow' mode (0.05..1.0, default 0.2).")},
				{"combat_speed", prop("number", "Target speed during active combat in 'flow' mode (0.5..5.0, default 1.0).")},
				{"safe_speed", prop("number", "Target fast-forward speed when lawn is empty/safe in 'flow' mode (1.0..20.0, default 3.0).")},
				{"max_speed", prop("number", "Global speed ceiling cap across all modes and pvz_advance calls (0.25..20.0, default 20.0).")},
				{"auto_collect", propDef("boolean", "Keep auto-collect enabled for sun/coins (default true; player's global F2 auto-collect switch always takes precedence and cannot be disabled via MCP).", true)},
				{"safety_brake_game_sec", prop("number", "Max game seconds allowed in bullet-time before slowing to 0.05x creep if AI stalls (0.5..10.0, default 3.0 = 15s real time at 0.2x).")}
			}),
		tool("pvz_advance",
			"Advance game simulation until a tactical event occurs or time elapses, then enter bullet-time slow-mo (default in 'flow' mode) or pause, returning the updated board state.",
			{
				{"seconds", prop("number", "Game seconds to advance (default 10.0, max 60.0). 1 second = 100 ticks. Prefer longer windows (15-30s) with targeted stop_on events for smooth flow.")},
				{"ticks", prop("integer", "Exact logic ticks to advance (overrides seconds if provided, 100 ticks = 1 second).")},
				{"speed", prop("number", "Optional explicit speed multiplier (0.25..20.0, clamped by max_speed). Omit in 'flow' mode to let auto_speed adapt smoothly (3.5x safe / 1.2x combat / 1.0x danger).")},
				{"auto_speed", propDef("boolean", "Adapt simulation speed automatically by battlefield danger during this advance (default true when 'speed' is omitted in 'flow' mode).", true)},
				{"auto_collect", propDef("boolean", "Automatically collect sun and coins that drop during this advance (default true; if global in-game auto-collect is ON, it stays active regardless).", true)},
				{"idle_mode", prop("string", "What happens when advance completes: 'slowmo' (smooth 0.2x bullet-time with safety brake, default in 'flow' mode), 'pause' (hard 0x freeze), or 'run' (keep running freely).")},
				{"stay_paused", prop("boolean", "Legacy boolean shortcut: false = idle_mode 'run'; true = use mode default ('slowmo' in flow, 'pause' in step_pause).")},
				{"observe_mode", propDef("string", "Detail mode for the returned 'state' payload: 'full' (default), 'compact' (recommended for Endless), or 'diff' (delta since last observe/advance).", "full")},
				{"include_ascii", propDef("boolean", "Include ASCII lawn diagram in the returned 'state' (default true).", true)},
				{"stop_on", {
					{"type", "object"},
					{"description", "Optional early-stop conditions to wake the AI immediately on key events."},
					{"properties", {
						{"zombie_spawned", prop("boolean", "Stop early as soon as live enemy zombie count increases.")},
						{"zombie_type_spawned", {
							{"type", "array"},
							{"items", {{"type", "string"}}},
							{"description", "Stop early when any listed zombie type spawns (e.g. ['gargantuar','redeyed_gargantuar','zomboni','balloon','digger','bungee','jack'])."}
						}},
						{"zombie_crossed_col", prop("integer", "Stop early if any live non-boss zombie reaches column <= N (0..8).")},
						{"wave_changed", prop("boolean", "Stop early when current_wave advances to a new wave.")},
						{"cob_ready", prop("boolean", "Stop early when a Cob Cannon finishes reloading and becomes ready.")},
						{"mower_triggered", prop("boolean", "Stop early if any lawn mower is triggered.")},
						{"sun_at_least", prop("integer", "Stop early when sun reaches at least this amount.")},
						{"seed_ready", prop("string", "Stop early when this seed name (or numeric slot) is off cooldown and affordable.")},
						{"plant_damaged", prop("boolean", "Stop early if total plant HP decreases.")},
						{"plant_hp_below_pct", prop("integer", "Stop early when any matching plant drops to <= N% HP (1..99), ignoring plants already below N% at advance start.")},
						{"plant_hp_filter", prop("string", "Optional seed filter for plant_hp_below_pct (e.g. 'pumpkin', 'tall_nut', 'wall_nut', or 'any').")},
						{"boss_ball_spawned", prop("boolean", "Stop early when Dr. Zomboss spits/rolls a fireball or iceball.")},
						{"boss_head_down", prop("boolean", "Stop early when Dr. Zomboss lowers his head into vulnerable state.")},
						{"conveyor_ready", prop("boolean", "Stop early when a new seed packet arrives on the conveyor belt.")},
						{"conveyor_seed", prop("string", "Optional seed name filter for conveyor_ready (e.g. 'jalapeno', 'ice_shroom', 'flower_pot').")},
						{"level_complete", prop("boolean", "Stop early when the level/stage enters victory or repick transition.")},
						{"seed_chooser_ready", prop("boolean", "Stop early once the Seed Chooser finishes sliding in and is ready for picks.")},
						{"scene_changed", propDef("boolean", "Stop early if the game scene changes (default true).", true)}
					}}
				}}
			}),
		tool("pvz_start_level",
			"Start/enter an Adventure level, Survival / Survival Endless mode, restart the current level, open Zen Garden, or return to the main menu.",
			{
				{"mode", prop("string", "Target mode: 'adventure' (default), 'survival_pool_endless' (or 'survival_endless'), 'survival_day_endless', 'survival_night_endless', 'survival_fog_endless', 'survival_roof_endless', 'survival_day', 'survival_night', 'survival_pool', 'survival_fog', 'survival_roof', 'survival_pool_hard', 'restart', 'main_menu', or 'zen_garden'.")},
				{"level", prop("integer", "Optional adventure level 1..50 (e.g. 1 = 1-1, 11 = 2-1, 21 = 3-1).")},
				{"game_mode", prop("integer", "Optional numeric GameMode enum override (e.g. 13 = Survival Pool Endless).")},
				{"load_saved", propDef("boolean", "Resume existing mid-level save for this mode if one exists (default true unless an explicit Adventure 'level' is passed; set false to erase the save and start fresh).", true)},
				{"auto_pause", propDef("boolean", "Freeze simulation immediately after entering the level (default true).", true)}
			}),
		tool("pvz_select_seeds",
			"Select plant seed packets on the Seed Chooser screen and optionally start the battle immediately. Supports Imitater via 'imitater:<seed>' (e.g. 'imitater:pumpkin').",
			{
				{"seeds", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "List of seed names or IDs to pick (e.g. ['sunflower','peashooter','wallnut','imitater:pumpkin'])."}}},
				{"clear_existing", propDef("boolean", "Clear already selected seeds before picking (default true).", true)},
				{"start_battle", propDef("boolean", "Immediately start the level after picking seeds (default true).", true)}
			},
			{"seeds"}),
		tool("pvz_can_place",
			"Check via native game rules (Board::CanPlantAt, cooldown, sun) whether a plant can be placed at (row, col).",
			{
				{"row", prop("integer", "Target row index (0..4 for 5-row maps, 0..5 for pool/fog).")},
				{"col", prop("integer", "Target column index (0..8, left to right).")},
				{"slot", prop("integer", "0-based seed bank slot index (alternative to 'seed').")},
				{"seed", prop("string", "Seed name or ID (alternative to 'slot').")}
			},
			{"row", "col"}),
		tool("pvz_place_plant",
			"Plant a seed from the seed bank at (row, col) using authentic game logic (deducts sun, triggers cooldown, handles upgrades/lilypads/pots).",
			{
				{"row", prop("integer", "Target row index (0..4 or 0..5).")},
				{"col", prop("integer", "Target column index (0..8).")},
				{"slot", prop("integer", "0-based seed bank slot index (alternative to 'seed').")},
				{"seed", prop("string", "Seed name to find in the seed bank (alternative to 'slot').")}
			},
			{"row", "col"}),
		tool("pvz_shovel",
			"Remove the top plant at (row, col) using the shovel.",
			{
				{"row", prop("integer", "Target row index (0..4 or 0..5).")},
				{"col", prop("integer", "Target column index (0..8).")}
			},
			{"row", "col"}),
		tool("pvz_collect",
			"Collect active sun, coins, diamonds (and optionally level awards) on the lawn.",
			{
				{"sun_only", prop("boolean", "Only collect sun drops (default false: collects sun and coins/diamonds).")},
				{"include_award", prop("boolean", "Also click/collect level-end trophies or new seed packets (default false).")}
			}),
		tool("pvz_fire_cob",
			"Fire a ready Cob Cannon at (target_row, target_col).",
			{
				{"target_row", prop("integer", "Target impact row (0..4 or 0..5).")},
				{"target_col", prop("integer", "Target impact column (0..8).")},
				{"cob_row", prop("integer", "Optional specific Cob Cannon row (auto-picks a ready cannon if omitted).")},
				{"cob_col", prop("integer", "Optional specific Cob Cannon column (auto-picks a ready cannon if omitted).")}
			},
			{"target_row", "target_col"}),
		tool("pvz_batch_actions",
			"Execute multiple board actions (place_plant, shovel, fire_cob, collect) sequentially within a single frozen game tick to minimize round-trips and latency.",
			{
				{"actions", {
					{"type", "array"},
					{"description", "Ordered list of action objects. Each item must have 'action' ('place_plant', 'shovel', 'fire_cob', or 'collect') plus that action's normal parameters."},
					{"items", {{"type", "object"}}}
				}},
				{"stop_on_error", prop("boolean", "Abort remaining actions if one fails (default false).")}
			},
			{"actions"}),
		tool("pvz_set_reflexes",
			"Configure native C++ millisecond standing orders (auto-reflexes) that execute automatically inside game ticks while you focus on high-level strategy. Every triggered reflex is reported in 'reflex_events' on the next observe/advance.",
			{
				{"auto_repair_pumpkin", prop("boolean", "Automatically repair damaged Pumpkins via Wall-nut First Aid when HP% <= pumpkin_repair_hp_pct and Pumpkin/Imitater-Pumpkin is ready.")},
				{"pumpkin_repair_hp_pct", prop("integer", "HP percentage threshold for auto_repair_pumpkin (5..90, default 35).")},
				{"auto_repair_wallnut", prop("boolean", "Automatically repair damaged Wall-nuts / Tall-nuts when HP% <= wallnut_repair_hp_pct and seed is ready.")},
				{"wallnut_repair_hp_pct", prop("integer", "HP percentage threshold for auto_repair_wallnut (5..90, default 35).")},
				{"auto_counter_boss_ball", prop("boolean", "During Dr. Zomboss fight, automatically plant Ice-shroom on fireballs and Jalapeno on iceball rows as soon as available.")},
				{"plant_queue", {
					{"type", "array"},
					{"description", "Queued standing build orders (max 16): engine automatically plants each {seed, row, col, max_wait_sec?} as soon as ready, affordable, and tile is plantable."},
					{"items", {
						{"type", "object"},
						{"properties", {
							{"seed", prop("string", "Seed name or 'imitater:<seed>'.")},
							{"row", prop("integer", "Target row (0..4 or 0..5).")},
							{"col", prop("integer", "Target col (0..8).")},
							{"max_wait_sec", prop("number", "Optional expiry in game seconds (1..300).")}
						}},
						{"required", {"seed", "row", "col"}}
					}}
				}},
				{"append_queue", propDef("boolean", "Append to existing plant_queue instead of replacing it (default false).", false)},
				{"clear_queue", propDef("boolean", "Clear all pending plant_queue orders (default false).", false)},
				{"disable_all", propDef("boolean", "Disable all reflexes and clear plant_queue (default false).", false)}
			}),
		tool("pvz_trace",
			"Inspect the built-in ring buffer (up to 64 entries) of recent MCP tool calls, arguments, latencies, wake reasons, and triggered reflexes for debugging.",
			{
				{"limit", propDef("integer", "Maximum recent trace entries to return (1..64, default 20).", 20)},
				{"clear", propDef("boolean", "Clear the trace buffer after reading (default false).", false)}
			}),
		tool("pvz_click",
			"Send a mouse click at logical game coordinates (0..799, 0..599) for dialogs, cutscenes, buttons, or UI widgets.",
			{
				{"x", prop("integer", "Logical X coordinate (0..799).")},
				{"y", prop("integer", "Logical Y coordinate (0..599).")},
				{"right_click", prop("boolean", "Send a right-click instead of left-click (default false).")}
			},
			{"x", "y"})
	})}};
}


} // namespace pvzp::mcp

using namespace pvzp::mcp;

McpServer::Impl::json McpServer::Impl::HandleJsonRpc(LawnApp* app, const json& req, bool& isNotification)
{
	bool hasId = req.contains("id");
	isNotification = !hasId;

	auto makeOk = [&](json result) -> json {
		json resp = {{"jsonrpc", "2.0"}, {"result", std::move(result)}};
		if (hasId) resp["id"] = req["id"];
		return resp;
	};
	auto makeErr = [&](int code, std::string msg) -> json {
		json resp = {{"jsonrpc", "2.0"}, {"error", {{"code", code}, {"message", std::move(msg)}}}};
		resp["id"] = hasId ? req["id"] : json(nullptr);
		return resp;
	};

	if (!req.contains("method") || !req["method"].is_string())
	{
		isNotification = false;
		return makeErr(-32600, "Invalid Request: missing string 'method'");
	}
	std::string method = req["method"].get<std::string>();

	if (method == "notifications/initialized" || method == "notifications/cancelled")
	{
		isNotification = true;
		return nullptr;
	}

	if (method == "initialize")
	{
		std::string clientProto = "2025-03-26";
		if (req.contains("params") && req["params"].is_object())
			clientProto = JsonGetString(req["params"], "protocolVersion", clientProto);
		return makeOk({
			{"protocolVersion", clientProto},
			{"capabilities", {{"tools", json::object()}, {"resources", json::object()}}},
			{"serverInfo", {{"name", "pvz-portable-mcp"}, {"version", "2.0.0"}}},
			{"instructions",
				"You are controlling Plants vs. Zombies (PvZ-Portable) directly via native engine hooks with Bullet-Time Flow pacing (default 'flow' mode) and native standing-order reflexes. "
				"To keep gameplay smooth and watchable without dead-stopping: use longer pvz_advance windows (15-30s) with auto_collect=true, OMIT 'speed' so the engine smoothly auto-adjusts via clean integer gears (3.0x safe, 2.0x light skirmish, 1.0x combat, 4.0x pure cutscenes), use observe_mode='compact' or 'diff' in Endless/long levels to slash token overhead, and wake only on meaningful stop_on events (sun_at_least, zombie_spawned, zombie_type_spawned, wave_changed, cob_ready, zombie_crossed_col, plant_hp_below_pct, boss_ball_spawned, boss_head_down, conveyor_ready, level_complete, mower_triggered). "
				"Delegate mechanical millisecond tasks (auto_repair_pumpkin, auto_repair_wallnut, auto_counter_boss_ball, plant_queue) to pvz_set_reflexes so the C++ engine reacts instantaneously while you focus on macro strategy and Cob Cannon timing (use zombie speed_px_per_sec & eta_col0_sec for lead-time planning). "
				"Custom house rules in this build: (1) Cob Cannons CAN wear 1 or 2 Pumpkins (4000/8000 HP relay anti-chew, compatible with auto_repair_pumpkin). (2) 7 Rare In-Field Fusion Plants (tiered sun inflation, plant catalyst onto base via pvz_place_plant; read pvz://guide/counters for exact numbers): jalapeno+spikerock=magma_spikerock, ice_shroom+cob_cannon=frost_cannon, magnet_shroom+gloom_shroom=storm_shroom, sunflower+tall_nut=solar_nut, cherry_bomb+pumpkin=cherry_pumpkin (anti-crush sacrifice + 3x3 1800 blast, works on Cob Cannons!), repeater+cattail=prismatic_cattail (4-spike shield-bypass + 2-target piercing homing volley with Frost/Butter/Inferno/Coin buffs), puff_shroom+hypno_shroom=jianshouqing_shroom (wakes immediately; eating mind-controls zombie + summons 4+2+2 mind-controlled Imps). "
				"When woken up, group all moves into one pvz_batch_actions call and immediately resume advancing. Reserve pvz_pause only for frame-tight micro emergencies, and use pvz_trace to audit recent calls/reflexes. "
				"During seed selection, ALWAYS inspect level_zombies in pvz_observe and call pvz_almanac (or read resources pvz://guide/counters and pvz://guide/formations) so you pick proper counters and obey nocturnal/aquatic/roof/upgrade rules."}
		});
	}

	if (method == "ping")
		return makeOk(json::object());

	if (method == "resources/list")
	{
		return makeOk({
			{"resources", json::array({
				{
					{"uri", "pvz://guide/counters"},
					{"name", "PvZ Zombie Counter Matrix & Hard Engine Rules"},
					{"description", "Engine-verified zombie HP/armor, best plant counters for every special zombie, and mandatory stage/upgrade rules."},
					{"mimeType", "text/markdown"}
				},
				{
					{"uri", "pvz://guide/formations"},
					{"name", "PvZ Stage Checklists & Formation Blueprints"},
					{"description", "Mandatory per-stage seed checklists, opening economy tempo, and exact (row, col) blueprints for Adventure and Survival Pool Endless (8-Cob & Cobless Winter-Melon/Gloom)."},
					{"mimeType", "text/markdown"}
				}
			})}
		});
	}

	if (method == "resources/read")
	{
		if (!req.contains("params") || !req["params"].is_object())
			return makeErr(-32602, "Missing params");
		if (!req["params"].contains("uri") || !req["params"]["uri"].is_string())
			return makeErr(-32602, "Missing string 'uri'");
		std::string uri = req["params"]["uri"].get<std::string>();
		if (uri == "pvz://guide/counters")
		{
			return makeOk({{"contents", json::array({{
				{"uri", uri}, {"mimeType", "text/markdown"}, {"text", GetGuideCountersMarkdown()}
			}})}});
		}
		if (uri == "pvz://guide/formations")
		{
			return makeOk({{"contents", json::array({{
				{"uri", uri}, {"mimeType", "text/markdown"}, {"text", GetGuideFormationsMarkdown()}
			}})}});
		}
		return makeErr(-32602, "Unknown resource URI: " + uri);
	}

	if (method == "tools/list")
		return makeOk(BuildToolsList());

	if (method == "tools/call")
	{
		if (!req.contains("params") || !req["params"].is_object())
			return makeErr(-32602, "Missing params");
		const json& params = req["params"];
		if (!params.contains("name") || !params["name"].is_string())
			return makeErr(-32602, "Missing string tool 'name'");
		std::string toolName = params["name"].get<std::string>();
		if (!IsKnownToolName(toolName))
			return makeErr(-32602, "Unknown tool: " + toolName);
		if (params.contains("arguments") && !params["arguments"].is_object() && !params["arguments"].is_null())
			return makeErr(-32602, "'arguments' must be an object");
		json toolArgs = (params.contains("arguments") && params["arguments"].is_object())
			? params["arguments"] : json::object();

		auto t0 = std::chrono::steady_clock::now();
		json toolResult;
		if (toolName == "pvz_advance")
			toolResult = HandleAdvanceTool(app, toolArgs);
		else if (toolName == "pvz_screenshot")
			toolResult = HandleScreenshotTool(app, toolArgs);
		else
			toolResult = RunOnMainThread([this, app, toolName, toolArgs]() {
				return ExecuteToolSync(app, toolName, toolArgs);
			});

		if (toolName != "pvz_trace")
		{
			int elapsedMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now() - t0).count());
			bool isErr = toolResult.value("isError", false);
			std::string summary;
			if (isErr && toolResult.contains("content") && toolResult["content"].is_array() && !toolResult["content"].empty())
				summary = toolResult["content"][0].value("text", std::string()).substr(0, 160);
			RecordTrace("tool", toolName, toolArgs, elapsedMs, isErr, summary);
		}
		return makeOk(std::move(toolResult));
	}

	return makeErr(-32601, "Method not found: " + method);
}

bool McpServer::Impl::StartHttpServer(LawnApp* app, uint16_t thePort, std::atomic<bool>& runningFlag, uint16_t& outPort)
{
	if (runningFlag.load()) return true;
	{
		std::scoped_lock lk(queueMutex);
		shuttingDown = false;
	}

	auto& svr = httpServer;
	svr.set_payload_max_length(1024 * 1024); // 1 MB cap

	// Security guard (MCP Streamable HTTP): enforce localhost Host (blocks DNS rebinding)
	// and reject cross-origin browser requests carrying an Origin header (blocks CSRF/exfiltration).
	svr.set_pre_routing_handler([thePort](const httplib::Request& req, httplib::Response& res) {
		if (req.has_header("Origin"))
		{
			res.status = 403;
			res.set_content(json({{"error", "Cross-origin browser requests are forbidden on localhost MCP."}}).dump(), "application/json");
			return httplib::Server::HandlerResponse::Handled;
		}
		if (!IsAllowedLocalHost(req.get_header_value("Host"), thePort))
		{
			res.status = 403;
			res.set_content(json({{"error", "Invalid Host header; only localhost/127.0.0.1 is permitted."}}).dump(), "application/json");
			return httplib::Server::HandlerResponse::Handled;
		}
		return httplib::Server::HandlerResponse::Unhandled;
	});

	auto healthHandler = [](const httplib::Request&, httplib::Response& res) {
		ApplyLocalHeaders(res);
		res.set_content(json({{"status", "ok"}, {"server", "pvz-portable-mcp"}, {"endpoint", "/mcp"}}).dump(), "application/json");
	};
	svr.Get("/health", healthHandler);
	svr.Get("/", healthHandler);
	svr.Get("/trace", [this](const httplib::Request& req, httplib::Response& res) {
		ApplyLocalHeaders(res);
		size_t limit = 30;
		if (req.has_param("limit"))
		{
			int parsed = 30;
			if (ParseStrictInt(req.get_param_value("limit"), parsed))
				limit = static_cast<size_t>(std::clamp(parsed, 1, static_cast<int>(kMaxTraceEntries)));
		}
		res.set_content(BuildTraceJson(limit, false).dump(), "application/json");
	});

	svr.Delete("/mcp", [](const httplib::Request&, httplib::Response& res) {
		ApplyLocalHeaders(res);
		res.set_content("{}", "application/json");
	});

	svr.Get("/mcp", [](const httplib::Request&, httplib::Response& res) {
		ApplyLocalHeaders(res);
		res.status = 405;
		res.set_content(json({{"error", "Use POST /mcp for Streamable HTTP MCP"}}).dump(), "application/json");
	});

	svr.Post("/mcp", [this, app](const httplib::Request& req, httplib::Response& res) {
		ApplyLocalHeaders(res);
		if (!IsJsonContentType(req.get_header_value("Content-Type")))
		{
			res.status = 415;
			res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32600}, {"message", "Content-Type must be application/json"}}}}).dump(), "application/json");
			return;
		}
		json parsed;
		try
		{
			parsed = json::parse(req.body);
		}
		catch (const std::exception&)
		{
			res.status = 400;
			res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", "Parse error"}}}}).dump(), "application/json");
			return;
		}

		try
		{
			if (parsed.is_array())
			{
				constexpr size_t kMaxRpcBatch = 32;
				if (parsed.empty() || parsed.size() > kMaxRpcBatch)
				{
					res.status = 400;
					res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32600}, {"message", "Invalid Request: batch must contain 1..32 items"}}}}).dump(), "application/json");
					return;
				}
				json batch = json::array();
				for (const auto& item : parsed)
				{
					{
						std::scoped_lock lk(queueMutex);
						if (shuttingDown)
						{
							res.status = 503;
							res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32000}, {"message", "Server shutting down"}}}}).dump(), "application/json");
							return;
						}
					}
					if (!item.is_object())
					{
						batch.push_back({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32600}, {"message", "Invalid Request"}}}});
						continue;
					}
					bool isNotif = false;
					json r = HandleJsonRpc(app, item, isNotif);
					if (!isNotif) batch.push_back(std::move(r));
				}
				if (batch.empty()) { res.status = 202; return; }
				res.set_content(batch.dump(), "application/json");
			}
			else if (parsed.is_object())
			{
				bool isNotif = false;
				json r = HandleJsonRpc(app, parsed, isNotif);
				if (isNotif) { res.status = 202; return; }
				res.set_content(r.dump(), "application/json");
			}
			else
			{
				res.status = 400;
				res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32600}, {"message", "Invalid Request"}}}}).dump(), "application/json");
			}
		}
		catch (const std::exception& e)
		{
			res.status = 200;
			res.set_content(json({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32603}, {"message", std::string("Internal error: ") + e.what()}}}}).dump(), "application/json");
		}
	});

	if (!svr.bind_to_port("127.0.0.1", static_cast<int>(thePort)))
	{
		PvzpLogLn("MCP server failed to bind 127.0.0.1:{}", thePort);
		return false;
	}

	outPort = thePort;
	runningFlag.store(true);
	PvzpLogLn("MCP Streamable HTTP server listening at http://127.0.0.1:{}/mcp", outPort);

	serverThread = std::thread([this]() {
		httpServer.listen_after_bind();
	});
	return true;
}

void McpServer::Impl::StopHttpServer(std::atomic<bool>& runningFlag)
{
	if (!runningFlag.exchange(false)) return;
	httpServer.stop();
	CancelPendingJobsOnShutdown();
	if (serverThread.joinable())
		serverThread.join();
}

#endif // PVZP_ENABLE_MCP
