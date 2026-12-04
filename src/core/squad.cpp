#include "core/squad.h"

#include "core/util.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>

namespace Squad
{
	Condition ConditionOf(float a_health, bool a_down, bool a_dead)
	{
		if (a_dead || a_down) return Condition::kDown;
		if (a_health < 0) return Condition::kUnknown;
		if (a_health <= 0.0f) return Condition::kDown;
		if (a_health > 0.6f) return Condition::kNominal;
		if (a_health >= 0.3f) return Condition::kCaution;
		return Condition::kCritical;
	}

	std::string Hex8(uint32_t a_id)
	{
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%08X", a_id);
		return buf;
	}

	uint32_t ParseHex(const std::string& a_text)
	{
		const std::string t = Trim(a_text);
		if (t.empty()) return 0;
		char*               end = nullptr;
		const unsigned long v = std::strtoul(t.c_str(), &end, 16);
		return end && *end == '\0' ? uint32_t(v) : 0;
	}

	std::vector<CrewInfo> ParseCrew(const std::string& a_json)
	{
		std::vector<CrewInfo> out;
		const auto            j = nlohmann::json::parse(a_json, nullptr, false);
		if (!j.is_array()) return out;
		for (const auto& e : j) {
			if (!e.is_object()) continue;
			CrewInfo c;
			if (e.contains("id") && e["id"].is_string()) c.id = ParseHex(e["id"].get<std::string>());
			if (e.contains("name") && e["name"].is_string()) c.name = e["name"].get<std::string>();
			if (e.contains("where") && e["where"].is_string()) c.where = e["where"].get<std::string>();
			if (e.contains("dead") && e["dead"].is_boolean()) c.dead = e["dead"].get<bool>();
			if (e.contains("distance") && e["distance"].is_number()) c.distance = e["distance"].get<float>();
			if (c.id && !c.name.empty()) out.push_back(std::move(c));
		}
		return out;
	}

	const char* CmdKey(Cmd a_cmd)
	{
		switch (a_cmd) {
		case Cmd::kFollow: return "follow";
		case Cmd::kHold: return "hold";
		case Cmd::kRally: return "rally";
		case Cmd::kInventory: return "inventory";
		case Cmd::kMain: return "main";
		case Cmd::kFix: return "fix";
		case Cmd::kDismiss: return "dismiss";
		case Cmd::kHire: return "hire";
		case Cmd::kAffinity: return "affinity";
		default: return "";
		}
	}

	Config Config::Defaults()
	{
		Config c;
		c.Parse(DefaultText());
		return c;
	}

	std::string Config::DefaultText()
	{
		return "; StarPhone Squad Link\n"
			   ";\n"
			   "; [constellation] names: wer unter \"Constellation\" steht (alle anderen unter \"Crew\"), mit ; getrennt.\n"
			   ";   Who is listed under \"Constellation\" (everyone else under \"Crew\"), separated by ;\n"
			   ";\n"
			   "; [commands]: Konsolenzeilen. {id} = Referenz-ID des Mitglieds, {name} = Name, {first} = Vorname (\"Sam\" bei \"Sam Coe\").\n"
			   ";   Mehrere Zeilen mit \" | \" trennen. Leer = der Befehl fehlt in der App.\n"
			   ";   \"..._all\" = Befehl fuer den ganzen Trupp; leer = der Einzelbefehl fuer jedes Mitglied.\n"
			   ";   Console lines. {id} = the member's reference id, {name} = name, {first} = first name. Separate several\n"
			   ";   lines with \" | \". Empty = the command is not shown. \"..._all\" = for the whole squad.\n"
			   ";\n"
			   ";   {quest:EditorID} = Form-ID einer Quest. \" || \" trennt Alternativen: die erste, deren Quests es gibt, gilt.\n"
			   ";   {quest:EditorID} = a quest's form id. \" || \" separates alternatives: the first whose quests exist is used.\n"
			   ";\n"
			   ";   Vorgaben: die Funktionen von The Gang's All Here (Quest TGAH_TerminalSystemQuest, wie im Terminal),\n"
			   ";   sonst das Folgen-System des Spiels (Quest SQ_Followers).\n"
			   "\n"
			   "[general]\n"
			   "version = 6\n"
			   "\n"
			   "[constellation]\n"
			   "names = Sarah Morgan; Sam Coe; Barrett; Andreja; Vasco\n"
			   "\n"
			   "[status]\n"
			   "; Wert (Actor Value), der zeigt, dass ein Begleiter fuer eine Mission festgelegt ist\n"
			   "locked_av = COM_PQ_LockedIn\n"
			   "; Roboter: statt des EKGs ein Oszilloskop ihres Energiekerns, mit ; getrennt\n"
			   "robots = Vasco\n"
			   "\n"
			   "[commands]\n"
			   "rally = {id}.moveto player\n"
			   "inventory = {id}.openactorcontainer 1\n"
			   "follow = cqf SQ_Followers \"SQ_FollowersScript.CommandFollow\" {id} | {id}.setav FollowerState {global:iFollower_Com_Follow} || {id}.evp | {id}.evp\n"
			   "hold = cqf {quest:TGAH_TerminalSystemQuest} \"Aurie:TGAH:Quest:TerminalSystemQuestScript.WaitFollower\" {id} || cqf SQ_Followers \"SQ_FollowersScript.CommandWait\" {id}\n"
			   "main = cqf {quest:TGAH_Companions} \"Aurie:TGAH:Quest:CompanionsScript.SetMainCompanion\" {id} || cgf \"Aurie:TGAH:Util.SetMC{first}\"\n"
			   "fix = cqf {quest:TGAH_TerminalSystemQuest} \"Aurie:TGAH:Quest:TerminalSystemQuestScript.TryStopFollowingFix\" {id}\n"
			   "dismiss = cqf {quest:TGAH_TerminalSystemQuest} \"Aurie:TGAH:Quest:TerminalSystemQuestScript.DismissFollower\" {id}\n"
			   "hire = cqf {quest:TGAH_TerminalSystemQuest} \"Aurie:TGAH:Quest:TerminalSystemQuestScript.TeleportFollower\" {id}\n"
			   "affinity =\n"
			   "; leer: der Einzelbefehl fuer jedes Mitglied (so erreichen sie auch Vasco und andere ausserhalb des Folgen-Systems)\n"
			   "follow_all =\n"
			   "hold_all =\n"
			   "rally_all =\n"
			   "dismiss_all =\n"
			   "affinity_all =\n";
	}

	void Config::Parse(const std::string& a_text)
	{
		std::string section;
		for (auto line : Split(ToUtf8(a_text), '\n')) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') continue;
			if (line.front() == '[' && line.back() == ']') {
				section = Lower(Trim(line.substr(1, line.size() - 2)));
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) continue;
			const std::string key = Lower(Trim(line.substr(0, eq))), value = Trim(line.substr(eq + 1));
			if (section == "constellation" && key == "names") {
				constellation.clear();
				for (const auto& n : Split(value, ';'))
					if (!Trim(n).empty()) constellation.push_back(Trim(n));
			} else if (section == "general" && key == "version") {
				version = std::atoi(value.c_str());
			} else if (section == "status" && key == "robots") {
				robots.clear();
				for (const auto& n : Split(value, ';'))
					if (!Trim(n).empty()) robots.push_back(Trim(n));
			} else if (section == "status" && key == "locked_av") {
				lockedAv = value;
			} else if (section == "commands") {
				commands[key] = value;
			}
		}
	}

	bool Config::IsRobot(const std::string& a_name) const
	{
		for (const auto& n : robots)
			if (IEquals(n, Trim(a_name))) return true;
		return false;
	}

	bool Config::IsConstellation(const std::string& a_name) const
	{
		for (const auto& n : constellation)
			if (IEquals(n, Trim(a_name))) return true;
		return false;
	}

	namespace
	{
		void ReplaceAll(std::string& a_text, const std::string& a_what, const std::string& a_with)
		{
			for (std::size_t p = 0; (p = a_text.find(a_what, p)) != std::string::npos; p += a_with.size()) a_text.replace(p, a_what.size(), a_with);
		}

		std::vector<std::string> Expand(const std::string& a_template, const Config::Target& a_who)
		{
			std::vector<std::string> out;
			std::string              all = a_template;
			const std::string        name = Trim(a_who.name);
			ReplaceAll(all, "{id}", Hex8(a_who.id));
			ReplaceAll(all, "{name}", name);
			ReplaceAll(all, "{first}", name.substr(0, name.find(' ')));
			for (std::size_t s = 0; s <= all.size();) {
				std::size_t e = all.find(" | ", s);
				if (e == std::string::npos) e = all.size();
				const std::string l = Trim(all.substr(s, e - s));
				if (!l.empty()) out.push_back(l);
				s = e + 3;
			}
			return out;
		}
	}

	std::string Config::Resolve(const std::string& a_line, const std::function<bool(const std::string&, uint32_t&)>& a_lookup,
		const std::function<bool(const std::string&, float&)>& a_global)
	{
		for (std::size_t s = 0; s <= a_line.size();) {
			std::size_t e = a_line.find(" || ", s);
			if (e == std::string::npos) e = a_line.size();
			std::string alt = Trim(a_line.substr(s, e - s));
			s = e + 4;
			bool ok = !alt.empty();
			for (std::size_t p; ok && (p = alt.find("{quest:")) != std::string::npos;) {
				const std::size_t q = alt.find('}', p);
				uint32_t          id = 0;
				if (q == std::string::npos || !a_lookup(alt.substr(p + 7, q - p - 7), id) || !id) ok = false;
				else alt.replace(p, q - p + 1, Hex8(id));
			}
			for (std::size_t p; ok && (p = alt.find("{global:")) != std::string::npos;) {
				const std::size_t q = alt.find('}', p);
				float             v = 0;
				if (q == std::string::npos || !a_global || !a_global(alt.substr(p + 8, q - p - 8), v)) ok = false;
				else {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "%g", double(v));
					alt.replace(p, q - p + 1, buf);
				}
			}
			if (ok) return alt;
		}
		return {};
	}

	std::vector<std::string> Config::Lines(Cmd a_cmd, const Target& a_who) const
	{
		const auto it = commands.find(CmdKey(a_cmd));
		if (it == commands.end() || Trim(it->second).empty()) return {};
		return Expand(it->second, a_who);
	}

	bool Config::Has(Cmd a_cmd) const
	{
		const auto it = commands.find(CmdKey(a_cmd));
		return it != commands.end() && !Trim(it->second).empty();
	}

	bool Config::HasSquad(Cmd a_cmd) const
	{
		const auto it = commands.find(std::string(CmdKey(a_cmd)) + "_all");
		return (it != commands.end() && !Trim(it->second).empty()) || Has(a_cmd);
	}

	std::vector<std::string> Config::SquadLines(Cmd a_cmd, const std::vector<Target>& a_who) const
	{
		std::vector<std::string> out;
		const auto               it = commands.find(std::string(CmdKey(a_cmd)) + "_all");
		if (it != commands.end() && !Trim(it->second).empty()) {
			const bool each = it->second.find("{id}") != std::string::npos || it->second.find("{name}") != std::string::npos ||
			                  it->second.find("{first}") != std::string::npos;
			if (!each) return Expand(it->second, {});
			for (const auto& w : a_who)
				for (auto& l : Expand(it->second, w)) out.push_back(std::move(l));
			return out;
		}
		for (const auto& w : a_who)
			for (auto& l : Lines(a_cmd, w)) out.push_back(std::move(l));
		return out;
	}
}
