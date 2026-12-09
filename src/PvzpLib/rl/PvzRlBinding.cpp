/*
 * PvZ-Portable Headless RL pybind11 Binding (v2 Universal 6x9 + 10-Slot)
 * Shares PvzRlFeatures with live F3 RlAutoPlay to guarantee zero train/inference drift.
 */

#include <pybind11/pybind11.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>

#include "../PvzRlFeatures.h"
#include "../RlAutoPlay.h"
#include "../PvzpStringFile.h"
#include "../../LawnApp.h"
#include "../../Resources.h"
#include "../../GameConstants.h"
#include "../../ConstEnums.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Challenge.h"
#include "../../Lawn/Coin.h"
#include "../../Lawn/Cutscene.h"
#include "../../Lawn/LawnMower.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/Zombie.h"
#include "../../Lawn/System/PlayerInfo.h"
#include "../../Lawn/System/ProfileMgr.h"
#include "../../Lawn/Widget/GameButton.h"
#include "../../Lawn/Widget/TitleScreen.h"
#include "../../Lawn/Widget/GameSelector.h"
#include "../../Lawn/Widget/SeedChooserScreen.h"
#include "widget/WidgetManager.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace py = pybind11;
using namespace Sexy;
using namespace pvzp::rl;

namespace
{

void KillAllScreens(LawnApp* app)
{
	if (app->mTitleScreen) app->LoadingCompleted();
	if (app->mCreditScreen) app->KillCreditScreen();
	if (app->mAwardScreen) app->KillAwardScreen();
	if (app->mChallengeScreen) app->KillChallengeScreen();
	app->KillStoreScreen();
	if (app->mGameSelector) app->KillGameSelector();
	if (app->mBoard) app->KillBoard();
}

void UnlockFullProfile(PlayerInfo* info)
{
	if (!info) return;
	info->mFinishedAdventure = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PACKET_UPGRADE] = 4; // 10 slots
	info->mPurchases[StoreItem::STORE_ITEM_POOL_CLEANER] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_ROOF_CLEANER] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_FIRSTAID] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_GATLINGPEA] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_TWINSUNFLOWER] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_GLOOMSHROOM] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_CATTAIL] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_WINTERMELON] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_GOLD_MAGNET] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_SPIKEROCK] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_COBCANNON] = 1;
	info->mPurchases[StoreItem::STORE_ITEM_PLANT_IMITATER] = 0; // avoid imitater chooser complexity
}

void LockFreshProfile(PlayerInfo* info)
{
	if (!info) return;
	info->mFinishedAdventure = 0;
	for (int i = 0; i < 80; ++i) info->mPurchases[i] = 0;
}

class PvzRlEnv
{
public:
	PvzRlEnv(const std::string& resDir, const std::string& saveDir, int frameSkip = 50, int maxSteps = 1200)
		: mResDir(resDir)
		, mSaveDir(saveDir)
		, mFrameSkip(std::max(1, frameSkip))
		, mMaxSteps(std::max(10, maxSteps))
	{
		if (gLawnApp != nullptr)
			throw std::runtime_error("Only one PvzRlEnv instance per process is supported.");

		setenv("PVZP_HEADLESS", "1", 1);
		setenv("SDL_AUDIODRIVER", "dummy", 1);
		std::filesystem::create_directories(mSaveDir);

		PvzpStringListSetColors(gLawnStringFormats, gLawnStringFormatCount);
		gExtractResourcesByName = Sexy::ExtractResourcesByName;

		gLawnApp = new LawnApp();
		gLawnApp->mOnlyAllowOneCopyToRun = false;

		std::vector<std::string> argStrs = {
			"pvz-rl",
			"-cheat",
			"-resdir", mResDir,
			"-savedir", mSaveDir
		};
		std::vector<char*> argv;
		argv.reserve(argStrs.size());
		for (auto& s : argStrs) argv.push_back(s.data());

		gLawnApp->SetArgs(static_cast<int>(argv.size()), argv.data());
		gLawnApp->Init();
		if (gLawnApp->mShutdown)
		{
			delete gLawnApp;
			gLawnApp = nullptr;
			throw std::runtime_error("LawnApp::Init() failed (check resdir: " + mResDir + ")");
		}

		gLawnApp->mLoadingThreadStarted = true;
		gLawnApp->LoadingThreadProc();
		gLawnApp->mLoadingThreadCompleted = true;
		gLawnApp->mLoaded = true;
		gLawnApp->LoadingThreadCompleted();
		if (gLawnApp->mTitleScreen)
			gLawnApp->LoadingCompleted();

		gLawnApp->mAutoCollect = true;
		gLawnApp->mActive = true;
		gLawnApp->mMinimized = false;
		gLawnApp->mHasFocus = true;

		if (!gLawnApp->mPlayerInfo)
			gLawnApp->mPlayerInfo = gLawnApp->mProfileMgr->AddProfile("rl_agent");
		if (!gLawnApp->mPlayerInfo)
			throw std::runtime_error("Failed to create RL player profile.");
	}

	~PvzRlEnv()
	{
		if (gLawnApp)
		{
			gLawnApp->Shutdown();
			delete gLawnApp;
			gLawnApp = nullptr;
			SDL_Quit();
		}
	}

	py::tuple reset(int gameMode = 0, int level = 4, int seed = -1, bool randomizeDeck = true, bool unlockAll = true, int maxStepsOverride = -1)
	{
		mGameMode = static_cast<GameMode>(std::clamp(gameMode, 0, static_cast<int>(GameMode::NUM_GAME_MODES) - 1));
		mLevel = std::clamp(level, 1, 50);
		mRandomizeDeck = randomizeDeck;
		mActiveMaxSteps = (maxStepsOverride > 0) ? maxStepsOverride : mMaxSteps;

		if (seed >= 0)
		{
			std::srand(static_cast<unsigned int>(seed));
			mRng.seed(static_cast<uint32_t>(seed));
		}

		LawnApp* app = gLawnApp;
		KillAllScreens(app);
		app->mBoardResult = BoardResult::BOARDRESULT_NONE;
		app->mActive = true;
		app->mMinimized = false;
		app->mHasFocus = true;

		if (unlockAll || mGameMode != GameMode::GAMEMODE_ADVENTURE)
			UnlockFullProfile(app->mPlayerInfo);
		else
			LockFreshProfile(app->mPlayerInfo);

		app->mPlayerInfo->SetLevel(mLevel);
		app->PreNewGame(mGameMode, false);

		EnterPlayingScene(app);

		// Advance 1 tick so Board::UpdateGame() runs mMainCounter==1 tutorial init, then disable tutorial
		app->UpdateFrames();
		if (app->mBoard)
		{
			app->mBoard->mTutorialState = TutorialState::TUTORIAL_OFF;
			app->mBoard->mPaused = false;
		}

		mStepCount = 0;
		mLastStandSetupSteps = 0;
		mTotalKills = 0;
		mTotalDamage = 0.0;
		mPlantsPlaced = 0;
		mSunflowersPlaced = 0;
		mShovelsUsed = 0;
		mCobsFired = 0;
		mMowersLost = 0;
		mSurvivalStagesCleared = 0;
		SyncTracker(app->mBoard);

		return py::make_tuple(MakeObs(app->mBoard), MakeMask(app->mBoard), BuildInfo(app, false, false, false));
	}

	py::tuple step(int action)
	{
		LawnApp* app = gLawnApp;
		Board* b = app->mBoard;
		if (!b)
			throw std::runtime_error("No active board; call reset() first.");

		float reward = 0.0f;
		ActionOutcome outcome = ExecuteTdAction(b, action);

		if (outcome.planted)
		{
			++mPlantsPlaced;
			if (IsSunflowerType(outcome.seedType)) ++mSunflowersPlaced;
		}
		if (outcome.shoveled)
		{
			++mShovelsUsed;
			float shovelPen = std::max(0.05f, 0.4f * static_cast<float>(outcome.plantCost) / 100.0f);
			reward -= shovelPen;
		}
		if (outcome.firedCob)
		{
			++mCobsFired;
		}

		// Handle Last Stand setup timeout so AI never stalls forever
		if (app->mGameMode == GameMode::GAMEMODE_CHALLENGE_LAST_STAND &&
		    b->mChallenge && b->mChallenge->mChallengeState == ChallengeState::STATECHALLENGE_NORMAL &&
		    b->mStoreButton && !b->mStoreButton->mBtnNoDraw)
		{
			++mLastStandSetupSteps;
			if (mLastStandSetupSteps >= 45 || b->mSunMoney < 50)
			{
				b->mChallenge->mChallengeState = ChallengeState::STATECHALLENGE_LAST_STAND_ONSLAUGHT;
				b->mStoreButton->mBtnNoDraw = true;
				b->mStoreButton->mDisabled = true;
				mLastStandSetupSteps = 0;
			}
		}

		bool won = false;
		bool lost = false;
		bool repickedSurvival = false;

		for (int i = 0; i < mFrameSkip; ++i)
		{
			AutoCollectResources(b, false);
			app->UpdateFrames();
			b = app->mBoard;
			if (!b)
			{
				won = (app->mBoardResult == BoardResult::BOARDRESULT_WON);
				lost = !won;
				break;
			}

			// Handle Crazy Dave mid-level interruptions if any
			if (b->IsScaryPotterDaveTalking() && b->mCutScene)
				b->mCutScene->AdvanceCrazyDaveDialog(true);

			// Survival multi-stage repick transition
			if (app->IsSurvivalMode() && app->mGameScene == GameScenes::SCENE_LEVEL_INTRO)
			{
				++mSurvivalStagesCleared;
				reward += 6.0f;
				EnterPlayingScene(app);
				b = app->mBoard;
				SyncTracker(b);
				repickedSurvival = true;
				break;
			}

			// Loss check
			if (app->mGameScene == GameScenes::SCENE_ZOMBIES_WON || app->mBoardResult == BoardResult::BOARDRESULT_LOST)
			{
				lost = true;
				break;
			}

			// Win check (distinguish Survival intermediate stage vs final stage!)
			bool boardDone = (b->mLevelComplete || b->mLevelAwardSpawned || app->mBoardResult == BoardResult::BOARDRESULT_WON);
			if (boardDone)
			{
				if (app->IsSurvivalMode())
				{
					if (b->IsFinalSurvivalStage())
					{
						won = true;
						break;
					}
					// Intermediate survival stage: let CheckForGameEnd transition to SCENE_LEVEL_INTRO
				}
				else
				{
					won = true;
					break;
				}
			}
		}

		++mStepCount;
		bool truncated = (!won && !lost && mStepCount >= mActiveMaxSteps);

		if (b && !repickedSurvival)
		{
			// 1. Detect lawn mowers lost per row (fixes Lawnmower Free-Kill Exploit!)
			bool rowLostMower[kRows] = {};
			bool curMowerReady[kRows] = {};
			int curMowersCount = 0;
			for (LawnMower* m : b->mLawnMowers)
			{
				if (m && !m->mDead && m->mRow >= 0 && m->mRow < kRows && m->mMowerState == LawnMowerState::MOWER_READY)
				{
					curMowerReady[m->mRow] = true;
					++curMowersCount;
				}
			}
			int mowersLostNow = 0;
			for (int r = 0; r < kRows; ++r)
			{
				if (mPrevMowerReady[r] && !curMowerReady[r])
				{
					rowLostMower[r] = true;
					++mowersLostNow;
				}
				mPrevMowerReady[r] = curMowerReady[r];
			}
			if (mowersLostNow > 0)
			{
				mMowersLost += mowersLostNow;
				reward -= 4.0f * static_cast<float>(mowersLostNow);
			}

			// 2. PBRS safe sunflower economy shaping (strictly zero-sum on shovel/replant!)
			int curSafeSunflowers = CountSafeSunflowers(b);
			int targetSunCap = b->StageIsNight() ? 6 : 8;
			int sunDelta = std::min(curSafeSunflowers, targetSunCap) - std::min(mPrevSafeSunflowers, targetSunCap);
			reward += 0.15f * static_cast<float>(sunDelta);
			mPrevSafeSunflowers = curSafeSunflowers;

			// 3. Plant eaten penalty (properly accounts for planted & shoveled this step!)
			int curNonInstant = CountNonInstantPlants(b);
			int expectedNonInstant = mPrevNonInstantPlants
				+ ((outcome.planted && !IsInstantType(outcome.seedType)) ? 1 : 0)
				- ((outcome.shoveled && !IsInstantType(outcome.seedType)) ? 1 : 0);
			if (curNonInstant < expectedNonInstant)
			{
				reward -= 0.15f * static_cast<float>(expectedNonInstant - curNonInstant);
			}
			mPrevNonInstantPlants = curNonInstant;

			// 4. Wave progress reward
			if (b->mCurrentWave > mPrevWave)
			{
				int wDelta = b->mCurrentWave - mPrevWave;
				reward += 0.4f * static_cast<float>(std::min(wDelta, 3));
				mPrevWave = b->mCurrentWave;
			}

			// 5. Zombie damage & kills (excluding PHASE_ZOMBIE_MOWERED and rows that just lost a mower!)
			struct ZSnap { int id; int hp; int row; };
			std::vector<ZSnap> curZombies;
			std::unordered_set<int> mowedIds;
			for (Zombie* z : b->mZombies)
			{
				if (!z) continue;
				int zid = static_cast<int>(b->mZombies.DataArrayGetID(z));
				if (z->mZombiePhase == ZombiePhase::PHASE_ZOMBIE_MOWERED)
				{
					mowedIds.insert(zid);
					continue;
				}
				if (!IsLiveEnemyZombie(z)) continue;
				curZombies.push_back({zid, ZombieTotalHp(z), z->mRow});
			}

			double dmgThisStep = 0.0;
			int killsThisStep = 0;
			for (const auto& prev : mPrevZombies)
			{
				if (mowedIds.count(prev.id)) continue;
				if (prev.row >= 0 && prev.row < kRows && rowLostMower[prev.row]) continue;

				bool found = false;
				for (const auto& cur : curZombies)
				{
					if (cur.id == prev.id)
					{
						found = true;
						if (cur.hp < prev.hp) dmgThisStep += (prev.hp - cur.hp);
						break;
					}
				}
				if (!found)
				{
					dmgThisStep += prev.hp;
					++killsThisStep;
				}
			}

			mTotalDamage += dmgThisStep;
			mTotalKills += killsThisStep;
			reward += static_cast<float>(dmgThisStep) * 0.0005f;
			reward += static_cast<float>(killsThisStep) * 0.08f;

			mPrevZombies.clear();
			mPrevZombies.reserve(curZombies.size());
			for (const auto& cz : curZombies)
				mPrevZombies.push_back({cz.id, cz.hp, cz.row});
			(void)curMowersCount;
		}

		if (won)
		{
			reward += 20.0f;
			if (mMowersLost == 0) reward += 5.0f;
		}
		if (lost)
		{
			reward -= 20.0f;
		}

		bool terminated = won || lost;
		py::array_t<float> obs = b ? MakeObs(b) : MakeZeroObs();
		py::array_t<bool> mask = b ? MakeMask(b) : MakeWaitOnlyMask();
		return py::make_tuple(obs, reward, terminated, truncated, mask, BuildInfo(app, won, lost, truncated));
	}

	int obs_dim() const { return kTdObsDim; }
	int num_actions() const { return kTdNumActions; }

private:
	struct TrackedZombie { int id; int hp; int row; };

	void EnterPlayingScene(LawnApp* app)
	{
		bool cancelledIntro = false;
		int guard = 0;
		while (app->mGameScene != GameScenes::SCENE_PLAYING && guard < 4000)
		{
			if (app->mBoard && app->mBoard->mCutScene && app->mGameScene == GameScenes::SCENE_LEVEL_INTRO)
			{
				if (!cancelledIntro && app->mBoard->mBoardUpdateCounter >= 1 && !app->mBoard->mCutScene->IsSurvivalRepick())
				{
					app->mBoard->mCutScene->CancelIntro();
					cancelledIntro = true;
				}
				if (app->mBoard->ChooseSeedsOnCurrentLevel() &&
				    app->mBoard->mCutScene->mSeedChoosing &&
				    app->mSeedChooserScreen)
				{
					AutoPickStructuredDeck(app);
				}
			}
			app->UpdateFrames();
			++guard;
		}

		if (!app->mBoard || app->mGameScene != GameScenes::SCENE_PLAYING)
		{
			throw std::runtime_error(
				"Failed to enter SCENE_PLAYING (mode=" + std::to_string(static_cast<int>(mGameMode)) +
				", level=" + std::to_string(mLevel) +
				", scene=" + std::to_string(static_cast<int>(app->mGameScene)) + ")");
		}
	}

	void AutoPickStructuredDeck(LawnApp* app)
	{
		SeedChooserScreen* sc = app->mSeedChooserScreen.get();
		Board* b = app->mBoard;
		if (!sc || !b || !b->mSeedBank) return;

		int maxSlots = std::min(b->mSeedBank->mNumPackets, kMaxSlots);

		// Land any flying seeds & clear non-Dave picks
		int kept = 0;
		for (int i = 0; i < NUM_SEEDS_IN_CHOOSER; ++i)
		{
			sc->LandFlyingSeed(sc->mChosenSeeds[i]);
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

		auto canPick = [&](SeedType st) -> bool {
			if (st == SeedType::SEED_NONE || st >= NUM_SEEDS_IN_CHOOSER || st == SeedType::SEED_IMITATER) return false;
			if (!app->HasSeedType(st) || sc->SeedNotAllowedToPick(st)) return false;
			return sc->mChosenSeeds[st].mSeedState == ChosenSeedState::SEED_IN_CHOOSER;
		};

		std::vector<SeedType> chosen;
		auto tryAdd = [&](SeedType st) {
			if (static_cast<int>(chosen.size()) + kept >= maxSlots) return;
			if (!canPick(st)) return;
			if (std::find(chosen.begin(), chosen.end(), st) != chosen.end()) return;
			chosen.push_back(st);
		};

		// 1. Terrain prerequisites & reliable core
		const bool isNight = b->StageIsNight();
		const bool hasPool = b->StageHasPool();
		const bool hasRoof = b->StageHasRoof();
		const bool hasFog = b->StageHasFog();

		if (hasPool) tryAdd(SeedType::SEED_LILYPAD);
		if (hasRoof) tryAdd(SeedType::SEED_FLOWERPOT);

		if (isNight)
		{
			tryAdd(SeedType::SEED_SUNSHROOM);
			tryAdd(SeedType::SEED_PUFFSHROOM);
			tryAdd(SeedType::SEED_FUMESHROOM);
			if (!hasPool && !hasRoof) tryAdd(SeedType::SEED_GRAVEBUSTER);
		}
		else
		{
			tryAdd(SeedType::SEED_SUNFLOWER);
			if (hasRoof)
			{
				tryAdd(SeedType::SEED_CABBAGEPULT);
				tryAdd(SeedType::SEED_KERNELPULT);
			}
			else
			{
				tryAdd(SeedType::SEED_PEASHOOTER);
				tryAdd(SeedType::SEED_REPEATER);
			}
		}

		// 2. Remaining slots: either structured random or canonical strong deck
		std::vector<SeedType> pool;
		const SeedType dayPool[] = {
			SeedType::SEED_WALLNUT, SeedType::SEED_TALLNUT, SeedType::SEED_PUMPKINSHELL,
			SeedType::SEED_CHERRYBOMB, SeedType::SEED_JALAPENO, SeedType::SEED_SQUASH,
			SeedType::SEED_POTATOMINE, SeedType::SEED_SNOWPEA, SeedType::SEED_REPEATER,
			SeedType::SEED_THREEPEATER, SeedType::SEED_SPLITPEA, SeedType::SEED_STARFRUIT,
			SeedType::SEED_CABBAGEPULT, SeedType::SEED_KERNELPULT, SeedType::SEED_MELONPULT,
			SeedType::SEED_WINTERMELON, SeedType::SEED_TWINSUNFLOWER, SeedType::SEED_GATLINGPEA,
			SeedType::SEED_SPIKEWEED, SeedType::SEED_SPIKEROCK, SeedType::SEED_TORCHWOOD,
			SeedType::SEED_BLOVER, SeedType::SEED_CACTUS, SeedType::SEED_UMBRELLA,
			SeedType::SEED_CHOMPER, SeedType::SEED_TANGLEKELP, SeedType::SEED_CATTAIL,
			SeedType::SEED_GARLIC, SeedType::SEED_COBCANNON
		};
		const SeedType nightPool[] = {
			SeedType::SEED_SUNFLOWER, SeedType::SEED_SCAREDYSHROOM, SeedType::SEED_ICESHROOM,
			SeedType::SEED_DOOMSHROOM, SeedType::SEED_MAGNETSHROOM, SeedType::SEED_GLOOMSHROOM,
			SeedType::SEED_SEASHROOM, SeedType::SEED_PLANTERN, SeedType::SEED_BLOVER,
			SeedType::SEED_WALLNUT, SeedType::SEED_TALLNUT, SeedType::SEED_PUMPKINSHELL,
			SeedType::SEED_CHERRYBOMB, SeedType::SEED_JALAPENO, SeedType::SEED_SQUASH,
			SeedType::SEED_POTATOMINE, SeedType::SEED_REPEATER, SeedType::SEED_MELONPULT,
			SeedType::SEED_WINTERMELON, SeedType::SEED_CATTAIL, SeedType::SEED_SPLITPEA
		};

		if (isNight || hasFog)
		{
			for (SeedType st : nightPool) if (canPick(st)) pool.push_back(st);
		}
		for (SeedType st : dayPool)
		{
			if (canPick(st) && std::find(pool.begin(), pool.end(), st) == pool.end())
				pool.push_back(st);
		}

		if (mRandomizeDeck)
		{
			std::shuffle(pool.begin(), pool.end(), mRng);
		}
		for (SeedType st : pool)
		{
			if (static_cast<int>(chosen.size()) + kept >= maxSlots) break;
			tryAdd(st);
		}
		// Fallback fill from any unlocked seed if still short
		for (int i = 0; i < NUM_SEEDS_IN_CHOOSER && static_cast<int>(chosen.size()) + kept < maxSlots; ++i)
		{
			tryAdd(static_cast<SeedType>(i));
		}

		// CRITICAL: randomly shuffle slot order when mRandomizeDeck is true so policy is slot-equivariant!
		if (mRandomizeDeck)
		{
			std::shuffle(chosen.begin(), chosen.end(), mRng);
		}

		for (SeedType st : chosen)
		{
			if (sc->mSeedsInBank >= maxSlots) break;
			ChosenSeed& cs = sc->mChosenSeeds[st];
			cs.mTimeStartMotion = 0;
			cs.mTimeEndMotion = 0;
			sc->GetSeedPositionInBank(sc->mSeedsInBank, cs.mEndX, cs.mEndY);
			cs.mX = cs.mStartX = cs.mEndX;
			cs.mY = cs.mStartY = cs.mEndY;
			cs.mSeedState = ChosenSeedState::SEED_IN_BANK;
			cs.mSeedIndexInBank = sc->mSeedsInBank;
			sc->mSeedsInBank++;
		}

		// Close SeedChooser directly (bypasses OnStartButton modal warning dialogs!)
		if (b->mSeedBank->mY < 0)
			b->mSeedBank->Move(SEED_BANK_OFFSET_X, 0);
		sc->CloseSeedChooser();
	}

	void SyncTracker(Board* b)
	{
		for (int r = 0; r < kRows; ++r) mPrevMowerReady[r] = false;
		mPrevZombies.clear();
		if (!b) return;
		for (LawnMower* m : b->mLawnMowers)
		{
			if (m && !m->mDead && m->mRow >= 0 && m->mRow < kRows && m->mMowerState == LawnMowerState::MOWER_READY)
				mPrevMowerReady[m->mRow] = true;
		}
		mPrevSafeSunflowers = CountSafeSunflowers(b);
		mPrevNonInstantPlants = CountNonInstantPlants(b);
		mPrevWave = b->mCurrentWave;
		for (Zombie* z : b->mZombies)
		{
			if (!IsLiveEnemyZombie(z)) continue;
			mPrevZombies.push_back({static_cast<int>(b->mZombies.DataArrayGetID(z)), ZombieTotalHp(z), z->mRow});
		}
	}

	py::array_t<float> MakeObs(Board* b) const
	{
		py::array_t<float> arr(kTdObsDim);
		ExtractTdObservation(b, arr.mutable_data());
		return arr;
	}

	py::array_t<float> MakeZeroObs() const
	{
		py::array_t<float> arr(kTdObsDim);
		std::memset(arr.mutable_data(), 0, sizeof(float) * kTdObsDim);
		return arr;
	}

	py::array_t<bool> MakeMask(Board* b) const
	{
		py::array_t<bool> arr(kTdNumActions);
		BuildTdActionMask(b, arr.mutable_data());
		return arr;
	}

	py::array_t<bool> MakeWaitOnlyMask() const
	{
		py::array_t<bool> arr(kTdNumActions);
		bool* data = arr.mutable_data();
		std::memset(data, 0, sizeof(bool) * kTdNumActions);
		data[0] = true;
		return arr;
	}

	py::dict BuildInfo(LawnApp* app, bool won, bool lost, bool truncated) const
	{
		py::dict d;
		d["game_mode"] = static_cast<int>(mGameMode);
		d["level"] = mLevel;
		d["won"] = won;
		d["lost"] = lost;
		d["truncated"] = truncated;
		d["steps"] = mStepCount;
		d["kills"] = mTotalKills;
		d["damage"] = mTotalDamage;
		d["plants_placed"] = mPlantsPlaced;
		d["sunflowers_placed"] = mSunflowersPlaced;
		d["shovels_used"] = mShovelsUsed;
		d["cobs_fired"] = mCobsFired;
		d["mowers_lost"] = mMowersLost;
		d["survival_stages_cleared"] = mSurvivalStagesCleared;
		if (app->mBoard)
		{
			d["sun"] = app->mBoard->mSunMoney;
			d["wave"] = app->mBoard->mCurrentWave;
			d["total_waves"] = app->mBoard->mNumWaves;
			d["flags"] = app->mBoard->mChallenge ? app->mBoard->mChallenge->mSurvivalStage * 2 : (app->mBoard->mCurrentWave / 10);
		}
		return d;
	}

	std::string mResDir;
	std::string mSaveDir;
	GameMode mGameMode = GameMode::GAMEMODE_ADVENTURE;
	int mLevel = 4;
	int mFrameSkip = 50;
	int mMaxSteps = 1200;
	int mActiveMaxSteps = 1200;
	bool mRandomizeDeck = true;
	std::mt19937 mRng{42};

	int mStepCount = 0;
	int mLastStandSetupSteps = 0;
	int mTotalKills = 0;
	double mTotalDamage = 0.0;
	int mPlantsPlaced = 0;
	int mSunflowersPlaced = 0;
	int mShovelsUsed = 0;
	int mCobsFired = 0;
	int mMowersLost = 0;
	int mSurvivalStagesCleared = 0;

	bool mPrevMowerReady[kRows] = {};
	int mPrevSafeSunflowers = 0;
	int mPrevNonInstantPlants = 0;
	int mPrevWave = 0;
	std::vector<TrackedZombie> mPrevZombies;
};

} // namespace

PYBIND11_MODULE(pvz_rl, m)
{
	m.doc() = "PvZ-Portable headless universal 6x9 RL environment (v2)";
	py::class_<PvzRlEnv>(m, "PvzRlEnv")
		.def(py::init<const std::string&, const std::string&, int, int>(),
			py::arg("res_dir"),
			py::arg("save_dir"),
			py::arg("frame_skip") = 50,
			py::arg("max_steps") = 1200)
		.def("reset", &PvzRlEnv::reset,
			py::arg("game_mode") = 0,
			py::arg("level") = 4,
			py::arg("seed") = -1,
			py::arg("randomize_deck") = true,
			py::arg("unlock_all") = true,
			py::arg("max_steps") = -1)
		.def("step", &PvzRlEnv::step, py::arg("action"))
		.def_property_readonly("obs_dim", &PvzRlEnv::obs_dim)
		.def_property_readonly("num_actions", &PvzRlEnv::num_actions);

	m.def("forward_td_bin", [](const std::string& binPath, py::array_t<float, py::array::c_style | py::array::forcecast> obs) {
		if (obs.size() != kTdObsDim)
			throw std::runtime_error("obs size mismatch");
		py::array_t<float> out(kTdNumActions);
		if (!ForwardTdPolicyForTest(binPath, obs.data(), out.mutable_data()))
			throw std::runtime_error("Failed to load PVZR v2 bin: " + binPath);
		return out;
	});
}
