// Squad Link's pages as pictures (canvas pages). The app fills in a scene; it is drawn here on the worker thread.
// Landscape screens get the list and the detail panel side by side, upright ones the list alone.
#pragma once

#include "core/canvas.h"
#include "core/squad.h"

#include <string>
#include <utility>
#include <vector>

namespace Squad
{
	using Prompts = std::vector<std::pair<std::string, std::string>>;  // key help: (key, label)

	// line icons in front of the member commands
	enum class Glyph
	{
		kNone,
		kSummon,
		kFollow,
		kHold,
		kInventory,
		kPlus,   // green: activate (+ Squad)
		kMinus   // red: dismiss, deactivate, delete
	};

	struct Button
	{
		std::string label;
		bool        enabled = true, danger = false, good = false;
		Glyph       glyph = Glyph::kNone;
	};

	struct Row
	{
		bool        heading = false;  // "IM TRUPP" / "VERFÜGBAR" with a count on the right
		std::string name, sub, count;
		Condition   cond = Condition::kUnknown;
		bool        active = true;   // in the squad (else: available, drawn grey)
		bool        locked = false;  // held by a mission
		bool        combat = false;
		std::string chip;            // NOMINAL / CAUTION / ... / BEREIT / GESPERRT
		bool        tinted = false;  // a heading in this colour (with a rule), a row with this colour bar (squads)
		Rgb         tint{};
	};

	struct Detail
	{
		bool                                             show = false;
		std::string                                      name, sub, initials;
		Image                                            avatar;  // empty: initials
		Condition                                        cond = Condition::kUnknown;
		bool                                             active = true, combat = false;
		float                                            health = -1;
		std::string                                      condLabel, chip;
		std::vector<std::pair<std::string, std::string>> rows;  // label, value
		int                                              hotRow = -1;  // a row drawn red (combat)
		std::vector<Button>                              actions;
		std::string                                      hint;  // under the facts (e.g. how to set up the commands)
		int                                              phase = 0;  // running names (one step a redraw)
		float                                            time = -1;  // seconds for the heart monitor (-1: phase / 10)
		uint32_t                                         seed = 0;   // the member's id: each has a heart of their own
		bool                                             robot = false;  // an oscilloscope of the power core instead
		// a saved squad instead of a member: its name in its colour, the members as tiles
		struct Tile
		{
			std::string name, initials;
			Image       avatar;
			Condition   cond = Condition::kUnknown;
			bool        active = false;
		};
		bool              squad = false;
		Rgb               tint{};
		std::vector<Tile> tiles;
	};

	struct Menu
	{
		bool                open = false;
		std::string         title;
		std::vector<Button> items;
		int                 sel = 0;
	};

	struct SquadScene
	{
		std::string              header, right, combatLabel, idleLabel;
		bool                     combat = false;     // the player or a member is in combat
		std::string              settingsLabel;      // the button at the right of the squad's commands
		bool                     settingsSel = false;
		std::string              squadLabel;  // "GANZER TRUPP"
		std::vector<Button>      buttons;
		int                      button = -1;  // selected squad button, -1: the list has the focus
		std::vector<std::string> tabs;
		int                      tab = 0;
		std::vector<Row>         rows;
		int                      sel = -1;  // a row (not a heading)
		std::string              empty;     // shown without rows
		Detail                   detail;
		Menu                     menu;
		Prompts                  prompts;
		std::string              promptsLeft;
		// typing a name on the PC keyboard: a box over the panel
		bool                     typing = false;
		std::string              typingTitle, typingText, typingHint;
		bool                     caret = true;
	};

	struct SettingsScene
	{
		std::string                                      header;
		std::vector<std::pair<std::string, std::string>> rows;  // label, value
		int                                              sel = 0;
		int                                              actionRow = -1;
		std::vector<std::string>                         hints;  // per row: what it does (under the rows, for the selected one)  // a row that runs something (no ‹ › around the value)
		std::string                                      note;
		Prompts                                          prompts;
	};

	struct MessageScene
	{
		std::string header, title, text;
		Prompts     prompts;
	};

	// the avatar box (for loading pictures at the size they are shown)
	void AvatarSize(int a_w, int a_h, int& a_aw, int& a_ah);

	Image DrawSquad(const SquadScene& a_s, int a_w, int a_h);
	Image DrawSettings(const SettingsScene& a_s, int a_w, int a_h);
	Image DrawMessage(const MessageScene& a_s, int a_w, int a_h);
}
