#ifndef __PVZP_RL_AUTOPLAY_H__
#define __PVZP_RL_AUTOPLAY_H__

#include <string>

class Board;
class LawnApp;

namespace pvzp::rl
{
	// Loads the PVZR v2 universal TD policy if not already loaded.
	bool EnsurePolicyLoaded();

	// Unified F3 toggle callable from both Board::KeyDown and SeedChooserScreen::KeyDown.
	void ToggleAutoPlay(LawnApp* app);

	// Runs one auto-play tick inside Board::Update() (after mTimeStopCounter guard).
	void TickAutoPlay(Board* board);

	// Helper for automated parity tests: run forward pass on raw obs -> logits.
	bool ForwardTdPolicyForTest(const std::string& binPath, const float* obs, float* outLogits);
}

#endif // __PVZP_RL_AUTOPLAY_H__
