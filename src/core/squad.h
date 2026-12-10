// Squad Link's data: the members (followers and crew), their condition, and the settings file with the commands.
// Plain C++ without game or Windows headers, so the tests can use it.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Squad
{
	enum class Group { kConstellation = 0, kCrew = 1 };

	// what the list shows instead of numbers: from the health share, or down (bleeding out) / unknown
	enum class Condition { kUnknown, kNominal, kCaution, kCritical, kDown };
	Condition ConditionOf(float a_health, bool a_down, bool a_dead);

	// one actor as the game sees it now (Host::Live)
	struct Live
	{
		uint32_t    id = 0;
		std::string name;
		bool        teammate = false;  // following the player (the game's teammate flag)
		bool        loaded = false;    // near the player (in the game's high process list)
		bool        dead = false, down = false, combat = false, locked = false;
		float       health = -1;    // 0..1, -1 unknown
		float       distance = -1;  // metres, -1 not near
		int         waiting = -1;   // the game's follower state: 1 waiting, 0 following, -1 unknown
		bool        crew = false;   // in one of the game's crew factions (hired crew, recruited companions)
		bool        unique = false; // a named person (the base actor's unique flag), not generic crew
		uint32_t    base = 0;       // the base actor (for the log)
		int         follower = -1;  // FOL_ActiveFollower, as TGAH reads it: 1 an active follower (also while waiting), -1 unknown
		int         listed = -1;    // in TGAH's crew list if recruited: a companion (COM_AvailableCompanion) or elite / generic
		                            // crew (keywords Crew_CrewTypeElite / Crew_CrewTypeGeneric); 0 not (outpost robots, copies)
	};

	// a member of the home ship's crew or a following companion, from the phone (Fetch "crew")
	struct CrewInfo
	{
		uint32_t    id = 0;
		std::string name, where;
		bool        dead = false;
		float       distance = -1;
	};
	std::vector<CrewInfo> ParseCrew(const std::string& a_json);

	std::string Hex8(uint32_t a_id);
	uint32_t    ParseHex(const std::string& a_text);  // 0 if none

	// the commands Squad Link can give; each is a console line with {id} for the member's reference id, {name} for
	// the name and {first} for the first name ("Sam" for "Sam Coe")
	enum class Cmd { kFollow, kHold, kRally, kInventory, kMain, kFix, kDismiss, kHire, kAffinity, kCount };
	const char* CmdKey(Cmd a_cmd);  // "follow", "hold", ...

	// StarPhoneSquadLink.ini (next to the DLL): which names count as Constellation, the commands, the locked-in value
	inline constexpr int kConfigVersion = 6;  // 2: follow / hold / main set up; 3: the functions of The Gang's All Here; 4: Vasco is Constellation; 5: follow also sets FollowerState; 6: squad commands per member

	struct Config
	{
		std::vector<std::string>           constellation;  // names (any case)
		std::vector<std::string>           robots = { "Vasco" };  // [status] robots: a core monitor instead of the heart
		std::map<std::string, std::string> commands;       // "follow" = one member, "follow_all" = the whole squad
		std::string                        lockedAv = "COM_PQ_LockedIn";
		int                                version = 0;  // [general] version of the file (kConfigVersion when written now)

		static Config Defaults();
		void          Parse(const std::string& a_text);  // on top of what is set
		static std::string DefaultText();                // the file written when there is none

		bool IsConstellation(const std::string& a_name) const;
		bool IsRobot(const std::string& a_name) const;
		struct Target
		{
			uint32_t    id = 0;
			std::string name;
		};
		// console lines for one member (empty: not set up); several lines in the file are separated by " | "
		std::vector<std::string> Lines(Cmd a_cmd, const Target& a_who) const;
		// for the whole squad: the "_all" entry if there is one (with {id} it runs once per member), else the
		// member's command for each one
		std::vector<std::string> SquadLines(Cmd a_cmd, const std::vector<Target>& a_who) const;
		bool                     Has(Cmd a_cmd) const;
		// a line from Lines / SquadLines ready for the console: alternatives separated by " || ", the first whose
		// {quest:EditorID} forms all exist wins (a_lookup gives a form id for an editor id). Empty: none can run.
		// {quest:EDID} -> the quest's form id, {global:EDID} -> the global's value; " || " alternatives: the first that
		// resolves ("" if none does)
		static std::string Resolve(const std::string& a_line, const std::function<bool(const std::string&, uint32_t&)>& a_lookup,
			const std::function<bool(const std::string&, float&)>& a_global = nullptr);
		bool                     HasSquad(Cmd a_cmd) const;
	};
}
