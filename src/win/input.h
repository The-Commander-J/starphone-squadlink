// The PC keyboard and the controller while the app is in write mode. Windows only; no game headers (this file
// and input.cpp use <windows.h>, which does not mix with CommonLibSF).
//
// Keyboard: a message hook on the game window's thread turns key presses into characters with the keyboard layout
// of the player (umlauts, AltGr, Shift, Caps Lock) and keeps them away from the game while capturing.
// Phone keys: StarPhone Pro Max reads its keys (arrows, Enter, Backspace and Backspace held) with GetAsyncKeyState.
// While capturing, PhoneTest.dll's import of that function answers "not pressed", so the phone does nothing; a key
// still held when capturing ends stays "not pressed" for the phone until it is released.
// Controller: XInput (the game and the phone read the same pad; XInput allows several readers).
#pragma once

#include "core/app.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace WinInput
{
	void SetLog(std::function<void(const std::string&)> a_log);

	// on: start capturing (installs the hooks the first time). Returns true if the phone's keys are off.
	bool Capture(bool a_on);
	bool Capturing();

	// keys typed since the last call
	std::vector<Squad::Typed> Take();

	// XInput buttons held on any pad (Squad::PadButton masks), 0 without one
	uint32_t PadButtons();

	// the Windows UI language is German
	bool GermanWindows();
}
