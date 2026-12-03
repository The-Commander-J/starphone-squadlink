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
			   "; [commands]: Konsolenzeilen. {id} = Referenz-ID des Mitglieds (8 Hex-Ziffern). Mehrere Zeilen mit \" | \" trennen.\n"
			   ";   Leer = der Befehl ist ausgegraut. \"..._all\" = Befehl fuer den ganzen Trupp; leer = der Einzelbefehl fuer jeden.\n"
			   ";   Console lines. {id} = the member's reference id. Separate several lines with \" | \". Empty = greyed out.\n"
			   ";   \"..._all\" = for the whole squad; empty = the single command for each member.\n"
			   ";   follow / hold / main / fix / dismiss / hire / affinity: Funktionen von \"The Gang's All Here\" eintragen,\n"
			   ";   z. B. cqf <Quest> \"<Script>.<Funktion>\" {id}\n"
			   "\n"
			   "[constellation]\n"
			   "names = Sarah Morgan; Sam Coe; Barrett; Andreja\n"
			   "\n"
			   "[status]\n"
			   "; Wert (Actor Value), der zeigt, dass ein Begleiter fuer eine Mission festgelegt ist\n"
			   "locked_av = COM_PQ_LockedIn\n"
			   "\n"
			   "[commands]\n"
			   "rally = {id}.moveto player\n"
			   "inventory = {id}.openactorcontainer 1\n"
			   "follow =\n"
			   "hold =\n"
			   "main =\n"
			   "fix =\n"
			   "dismiss =\n"
			   "hire =\n"
			   "affinity =\n"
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
			} else if (section == "status" && key == "locked_av") {
				lockedAv = value;
			} else if (section == "commands") {
				commands[key] = value;
			}
		}
	}

	bool Config::IsConstellation(const std::string& a_name) const
	{
		for (const auto& n : constellation)
			if (IEquals(n, Trim(a_name))) return true;
		return false;
	}

	namespace
	{
		std::vector<std::string> Expand(const std::string& a_template, uint32_t a_id)
		{
			std::vector<std::string> out;
			std::string              all = a_template;
			for (std::size_t p; (p = all.find("{id}")) != std::string::npos;) all.replace(p, 4, Hex8(a_id));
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

	std::vector<std::string> Config::Lines(Cmd a_cmd, uint32_t a_id) const
	{
		const auto it = commands.find(CmdKey(a_cmd));
		if (it == commands.end() || Trim(it->second).empty()) return {};
		return Expand(it->second, a_id);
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

	std::vector<std::string> Config::SquadLines(Cmd a_cmd, const std::vector<uint32_t>& a_ids) const
	{
		std::vector<std::string> out;
		const auto               it = commands.find(std::string(CmdKey(a_cmd)) + "_all");
		if (it != commands.end() && !Trim(it->second).empty()) {
			if (it->second.find("{id}") == std::string::npos) return Expand(it->second, 0);
			for (const auto id : a_ids)
				for (auto& l : Expand(it->second, id)) out.push_back(std::move(l));
			return out;
		}
		for (const auto id : a_ids)
			for (auto& l : Lines(a_cmd, id)) out.push_back(std::move(l));
		return out;
	}
}
