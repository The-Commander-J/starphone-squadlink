#include "core/app.h"

#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <tuple>

namespace Squad
{
	namespace
	{
		const char* const kArrowsLR = "\xE2\x86\x90\xE2\x86\x92";
		const char* const kArrowsUD = "\xE2\x86\x91\xE2\x86\x93";
		const char* const kDot = "  \xC2\xB7  ";

		std::string Meters(float a_m)
		{
			char buf[32];
			if (a_m >= 1000.0f) std::snprintf(buf, sizeof(buf), "%.1f km", a_m / 1000.0f);
			else std::snprintf(buf, sizeof(buf), "%.0f m", a_m);
			return buf;
		}

		std::string Initials(const std::string& a_name)
		{
			// the first letters of the first and the last word ("Sarah Morgan" -> "SM")
			std::vector<std::string> words;
			for (const auto& w : Split(Trim(a_name), ' '))
				if (!w.empty()) words.push_back(w);
			auto first = [](const std::string& w) {
				std::size_t n = 1;
				while (n < w.size() && (uint8_t(w[n]) & 0xC0) == 0x80) ++n;
				return w.substr(0, n);
			};
			if (words.empty()) return "?";
			return first(words.front()) + (words.size() > 1 ? first(words.back()) : std::string());
		}

		// the squads' colours (headings, bars, names) and their first names
		Rgb SquadColor(int a_c)
		{
			static constexpr Rgb kColors[kMaxSquads] = { { 79, 194, 122 }, { 236, 150, 70 }, { 86, 190, 214 }, { 176, 136, 232 }, { 232, 112, 164 },
				{ 222, 196, 96 } };
			return kColors[std::size_t(((a_c % kMaxSquads) + kMaxSquads) % kMaxSquads)];
		}
		constexpr const char* kSquadNames[kMaxSquads] = { "Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot" };

		std::string FirstName(const std::string& a_name) { return a_name.substr(0, a_name.find(' ')); }

		std::string Upper(std::string a_text)
		{
			for (auto& ch : a_text)
				if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
			return a_text;
		}
	}

	std::string Settings::Save() const
	{
		nlohmann::json j = { { "language", language }, { "widget", widget }, { "notifyDown", notifyDown }, { "textInput", textInput } };
		return j.dump();
	}

	void Settings::Load(const std::string& a_text)
	{
		const auto j = nlohmann::json::parse(a_text, nullptr, false);
		if (!j.is_object()) return;
		try {
			language = std::clamp(j.value("language", 0), 0, 2);
			widget = j.value("widget", true);
			notifyDown = j.value("notifyDown", true);
			textInput = std::clamp(j.value("textInput", 0), 0, 2);
		} catch (...) {
		}
	}

	App::App(Host& a_host) :
		m_host(a_host), m_config(Config::Defaults())
	{}

	bool App::German() const
	{
		return m_settings.language == 1;  // English unless German is chosen
	}

	void App::Start()
	{
		std::string s;
		if (m_host.StoreGet(kGlobal, "settings", s)) m_settings.Load(s);
		LoadConfig();
		m_host.SetTimer("watch", 3000, true);  // condition checks while the phone is away (home screen line, message)
	}

	void App::LoadConfig()
	{
		m_config = Config::Defaults();
		const auto path = PathFromUtf8(m_host.DataDir()) / kIniName;
		if (const auto text = ReadFile(path, 1u << 20)) {
			m_config.version = 0;  // the file's own
			m_config.Parse(*text);
			if (m_config.version < kConfigVersion) {
				// an older file: keep it as .bak and write the new defaults
				WriteFile(PathFromUtf8(Utf8(path) + ".bak"), *text);
				m_config = Config::Defaults();
				if (WriteFile(path, Config::DefaultText())) m_host.Log(std::string("updated ") + kIniName + " (old one kept as .bak)");
			}
		} else if (WriteFile(path, Config::DefaultText())) {
			m_host.Log(std::string("wrote ") + kIniName + " with the default commands");
		}
		std::string have;
		for (int c = 0; c < int(Cmd::kCount); ++c)
			if (m_config.Has(Cmd(c))) have += std::string(have.empty() ? "" : ", ") + CmdKey(Cmd(c));
		m_host.Log("commands set up: " + (have.empty() ? std::string("none") : have));
	}

	// ---- per character: the members met, who holds position, the main companion ----

	bool App::LoadCharacter()
	{
		std::string text;
		if (!m_host.StoreGet(kCharacter, "squad", text)) {
			// none saved yet, or no character: a write tells them apart
			const std::string empty = "{}";
			if (!m_host.StoreSet(kCharacter, "squad", &empty)) {
				m_charLoaded = false;
				return false;
			}
			text = empty;
		}
		m_known.clear();
		m_holding.clear();
		m_main = 0;
		m_squads.clear();
		m_recruited.clear();
		m_temporary.clear();
		const auto j = nlohmann::json::parse(text, nullptr, false);
		if (j.is_object()) {
			try {
				// version 2: 0.1 test builds remembered every crew list of the game (shops too); start the list again
				if (j.contains("known") && j["known"].is_object() && j.value("v", 1) >= 2)
					for (const auto& [k, v] : j["known"].items())
						if (const uint32_t id = ParseHex(k); id && v.is_string()) m_known[id] = v.get<std::string>();
				if (j.contains("holding") && j["holding"].is_array())
					for (const auto& v : j["holding"])
						if (v.is_string())
							if (const uint32_t id = ParseHex(v.get<std::string>())) m_holding.insert(id);
				if (j.contains("main") && j["main"].is_string()) m_main = ParseHex(j["main"].get<std::string>());
				for (const auto& [key, set] : { std::pair<const char*, std::set<uint32_t>*>{ "recruited", &m_recruited }, { "temporary", &m_temporary } })
					if (j.contains(key) && j[key].is_array())
						for (const auto& v : j[key])
							if (v.is_string())
								if (const uint32_t id = ParseHex(v.get<std::string>())) set->insert(id);
				if (j.contains("squads") && j["squads"].is_array())
					for (const auto& q : j["squads"]) {
						if (!q.is_object() || int(m_squads.size()) >= kMaxSquads) continue;
						SavedSquad sq;
						sq.name = q.value("name", std::string());
						sq.color = q.value("color", int(m_squads.size()));
						if (q.contains("members") && q["members"].is_array())
							for (const auto& mm : q["members"])
								if (mm.is_array() && mm.size() == 2 && mm[0].is_string() && mm[1].is_string())
									if (const uint32_t id = ParseHex(mm[0].get<std::string>())) sq.members.push_back({ id, mm[1].get<std::string>() });
						if (Trim(sq.name).empty()) sq.name = kSquadNames[m_squads.size()];
						m_squads.push_back(std::move(sq));
					}
			} catch (...) {
			}
		}
		m_charLoaded = true;
		return true;
	}

	void App::SaveCharacter()
	{
		if (!m_charLoaded) return;
		nlohmann::json known = nlohmann::json::object(), holding = nlohmann::json::array();
		for (const auto& [id, name] : m_known) known[Hex8(id)] = name;
		for (const auto id : m_holding) holding.push_back(Hex8(id));
		nlohmann::json squads = nlohmann::json::array();
		for (const auto& q : m_squads) {
			nlohmann::json members = nlohmann::json::array();
			for (const auto& [id, name] : q.members) members.push_back({ Hex8(id), name });
			squads.push_back({ { "name", q.name }, { "color", q.color }, { "members", members } });
		}
		nlohmann::json recruited = nlohmann::json::array(), temporary = nlohmann::json::array();
		for (const auto id : m_recruited) recruited.push_back(Hex8(id));
		for (const auto id : m_temporary) temporary.push_back(Hex8(id));
		nlohmann::json j = { { "v", 2 }, { "known", known }, { "holding", holding }, { "main", m_main ? Hex8(m_main) : std::string() },
			{ "squads", squads }, { "recruited", recruited }, { "temporary", temporary } };
		const std::string text = j.dump();
		m_host.StoreSet(kCharacter, "squad", &text);
	}

	void App::Learn(uint32_t a_id, const std::string& a_name)
	{
		if (!a_id || Trim(a_name).empty()) return;
		auto it = m_known.find(a_id);
		if (it != m_known.end() && it->second == a_name) return;
		m_known[a_id] = a_name;
		SaveCharacter();
	}

	// ---- the members from the game ----

	void App::Refresh()
	{
		if (!m_charLoaded && !LoadCharacter()) {
			m_members.clear();
			return;
		}
		// the phone's crew list (home ship, with distances) and everyone hired or recruited (outposts too)
		std::vector<CrewInfo> crew = m_crew;
		for (const auto& r : m_roster)
			if (std::none_of(crew.begin(), crew.end(), [&](const CrewInfo& c) { return c.id == r.id; })) crew.push_back(r);
		std::vector<uint32_t> ids;
		for (const auto& [id, name] : m_known) ids.push_back(id);
		for (const auto& c : crew) ids.push_back(c.id);
		for (const auto id : m_holding) ids.push_back(id);
		std::sort(ids.begin(), ids.end());
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

		std::vector<Squad::Live> live;
		bool                     combat = false;
		if (!m_host.Live(ids, m_config.lockedAv, combat, live)) return;  // keep what we had (loading screen, menu)
		{
			// who is in combat, in the log when it changes (to check the game's combat state)
			std::string who = combat ? "player" : "";
			for (const auto& l : live)
				if (l.combat) who += (who.empty() ? "" : ", ") + l.name;
			if (who != m_combatWho) m_host.Log("combat: " + (who.empty() ? std::string("nobody") : who));
			m_combatWho = who;
		}
		m_combat = combat;

		std::map<uint32_t, const Squad::Live*> byId;
		for (const auto& l : live) byId[l.id] = &l;
		{
			// people remembered whom the game no longer has (temporary references that are gone, like copies of
			// Alden Clarke or crew for hire met once): forgotten, unless the phone or the roster still lists them
			std::string gone;
			for (auto it = m_known.begin(); it != m_known.end();) {
				const uint32_t id = it->first;
				if (!byId.count(id) && std::none_of(crew.begin(), crew.end(), [&](const CrewInfo& c) { return c.id == id; })) {
					gone += (gone.empty() ? "" : "; ") + it->second + " [" + Hex8(id) + "]";
					it = m_known.erase(it);
				} else
					++it;
			}
			if (!gone.empty()) {
				m_host.Log("forgotten (no longer in the game): " + gone);
				SaveCharacter();
			}
		}
		std::map<uint32_t, const CrewInfo*> crewById;
		for (const auto& c : crew) crewById[c.id] = &c;

		std::vector<Member> active, avail;
		auto make = [&](uint32_t a_id) {
			Member m;
			m.id = a_id;
			const auto li = byId.find(a_id);
			const auto ci = crewById.find(a_id);
			const auto ki = m_known.find(a_id);
			if (li != byId.end()) {
				const Squad::Live& l = *li->second;
				m.name = l.name;
				m.dead = l.dead;
				m.combat = l.combat;
				m.locked = l.locked;
				m.loaded = l.loaded;
				m.health = l.health;
				m.distance = l.distance;
				m.cond = ConditionOf(l.health, l.down, l.dead);
				m.unique = l.unique;
				m.base = l.base;
				m.listed = l.listed;
			}
			if (ci != crewById.end()) {
				if (m.name.empty()) m.name = ci->second->name;
				m.where = ci->second->where;
				m.dead = m.dead || ci->second->dead;
			}
			if (m.name.empty() && ki != m_known.end()) m.name = ki->second;
			m.group = m_config.IsConstellation(m.name) ? Group::kConstellation : Group::kCrew;
			// waiting: the game's follower state when it is known, else what Squad Link told them
			m.holding = li != byId.end() && li->second->waiting >= 0 ? li->second->waiting == 1 : m_holding.count(a_id) > 0;
			return m;
		};

		// who is a real companion or crew member: the game's crew factions, outposts, the ship's crew while not following
		// (the phone's crew list has the followers too), and everyone Squad Link activated; the rest following are quest
		// followers (The Gang's All Here 4.x leaves them out of Dismiss All the same way)
		// along, as the TGAH terminal sees it: an active follower (FOL_ActiveFollower, also while waiting); the game's
		// teammate flag alone (quest followers) only while near, so a stale flag on someone far away does not count
		auto along = [](const Squad::Live& l) { return l.follower == 1 || (l.teammate && (l.follower < 0 || l.loaded)); };
		{
			const std::size_t before = m_recruited.size(), tempBefore = m_temporary.size();
			for (const auto& l : live)
				if (l.crew || l.follower == 1) m_recruited.insert(l.id);
			for (const auto& r : m_roster) m_recruited.insert(r.id);
			for (const auto& c : m_crew)
				if (const auto li = byId.find(c.id); li != byId.end() && !li->second->teammate) m_recruited.insert(c.id);
			for (const auto& l : live)
				if (along(l) && !l.name.empty() && !m_config.IsConstellation(l.name) && !m_recruited.count(l.id)) m_temporary.insert(l.id);
			if (m_recruited.size() != before || m_temporary.size() != tempBefore) SaveCharacter();
		}
		auto temporary = [&](uint32_t a_id, const std::string& a_name) { return !m_config.IsConstellation(a_name) && !m_recruited.count(a_id); };

		std::set<uint32_t> inSquad;
		std::string        tempLog;
		for (const auto& l : live) {
			if (!along(l) || l.name.empty()) continue;
			Member m = make(l.id);
			m.active = true;
			m.temporary = temporary(l.id, l.name);
			if (m.temporary) tempLog += (tempLog.empty() ? "" : ", ") + l.name;
			else Learn(l.id, l.name);  // quest followers are not remembered
			active.push_back(std::move(m));
			inSquad.insert(l.id);
		}
		if (tempLog != m_tempLog) m_host.Log("quest followers: " + (tempLog.empty() ? std::string("none") : tempLog));
		{
			// who counts as along and why, in the log when it changes (teammate: the game's own flag)
			std::string why;
			for (const auto& l : live)
				if ((l.teammate || l.follower == 1) && !l.name.empty())
					why += (why.empty() ? "" : "; ") + l.name + " [" + Hex8(l.id) + "]" + (l.teammate ? " teammate" : "") +
					       (l.follower == 1 ? " follower" : l.follower == 0 ? " not follower" : "") + (l.loaded ? " near" : " far") +
					       (along(l) ? "" : " (not counted)") + ", state " + std::to_string(l.waiting) + (l.crew ? ", crew" : "");
			for (const auto id : m_holding)
				if (!inSquad.count(id))
					if (const auto li = byId.find(id); li != byId.end()) why += (why.empty() ? "" : "; ") + li->second->name + " [" + Hex8(id) + "] held by Squad Link";
			if (why != m_activeLog) m_host.Log("along: " + (why.empty() ? std::string("nobody") : why));
			m_activeLog = why;
		}
		m_tempLog = tempLog;
		// members told to hold position stay in the squad (the game may drop their teammate flag while they wait),
		// until the game says they follow again (or were dismissed some other way)
		bool pruned = false;
		for (auto it = m_holding.begin(); it != m_holding.end();) {
			const auto li = byId.find(*it);
			// dismissed: following again, or no longer an active follower at all (TGAH's check)
			if (li != byId.end() && !li->second->teammate && (li->second->waiting == 0 || li->second->follower == 0)) it = m_holding.erase(it), pruned = true;
			else ++it;
		}
		if (pruned) SaveCharacter();
		for (const auto id : m_holding) {
			if (inSquad.count(id)) continue;
			Member m = make(id);
			if (m.name.empty() || m.dead) continue;
			m.active = true;
			active.push_back(std::move(m));
			inSquad.insert(id);
		}
		// the rest: crew of the home ship and everyone met before (never met: not shown)
		// (only the phone's ship crew is remembered; ships and outposts are read again every time)
		for (const auto& c : m_crew) Learn(c.id, c.name);
		std::set<uint32_t>    seenAvail;
		std::string unlisted;
		auto addAvail = [&](uint32_t id) {
			if (inSquad.count(id) || !seenAvail.insert(id).second) return;
			if (m_temporary.count(id) && !m_recruited.count(id)) return;  // a quest follower who left
			Member m = make(id);
			if (m.name.empty() || m.dead) return;
			// TGAH lists only companions and elite or generic crew (no outpost robots, no stray copies)
			if (m.listed == 0 && m.group != Group::kConstellation) {
				unlisted += (unlisted.empty() ? "" : "; ") + m.name + " [" + Hex8(m.id) + "]";
				return;
			}
			avail.push_back(std::move(m));
		};
		for (const auto& [id, name] : m_known) addAvail(id);
		for (const auto& r : m_roster) addAvail(r.id);
		// one entry a name for named people: the game keeps copies of some (Alden Clarke: one at an outpost, one
		// nowhere); generic crew share names (Ballistic Weapons Specialist) and stay apart. Not on the crew roster
		// counts as named too (only met people, from the phone's crew list). The copy with a place is kept.
		{
			std::set<uint32_t> roster;
			for (const auto& r : m_roster) roster.insert(r.id);
			auto named = [&](const Member& m) { return m.unique || m.group == Group::kConstellation || !roster.count(m.id); };
			std::set<std::string> along;
			for (const auto& m : active)
				if (named(m)) along.insert(Lower(m.name));
			std::map<std::string, size_t> first;
			std::vector<Member>           kept;
			std::string                   dupLog;
			auto note = [&](const Member& m, const char* what) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), " [%08X base %08X] ", m.id, m.base);
				dupLog += (dupLog.empty() ? "" : "; ") + m.name + buf + (m.where.empty() ? "nowhere" : m.where) + " " + what;
			};
			for (auto& m : avail) {
				if (!named(m)) {
					kept.push_back(std::move(m));
					continue;
				}
				const std::string low = Lower(m.name);
				if (along.count(low)) {
					note(m, "hidden (active)");
					continue;
				}
				const auto f = first.find(low);
				if (f == first.end()) {
					first[low] = kept.size();
					kept.push_back(std::move(m));
				} else if (kept[f->second].where.empty() && !m.where.empty()) {
					note(kept[f->second], "hidden");
					kept[f->second] = std::move(m);
				} else
					note(m, "hidden");
			}
			avail = std::move(kept);
			if (dupLog != m_dupLog) m_host.Log("same name: " + (dupLog.empty() ? std::string("none") : dupLog));
			m_dupLog = dupLog;
			if (unlisted != m_unlistedLog) m_host.Log("not in TGAH's list: " + (unlisted.empty() ? std::string("none") : unlisted));
			m_unlistedLog = unlisted;
		}
		const uint32_t main = m_main;
		std::stable_sort(active.begin(), active.end(), [main](const Member& a, const Member& b) {
			if ((a.id == main) != (b.id == main)) return a.id == main;
			return a.name < b.name;
		});
		std::stable_sort(avail.begin(), avail.end(), [](const Member& a, const Member& b) {
			if (a.locked != b.locked) return !a.locked;
			return a.name < b.name;
		});
		m_members = std::move(active);
		for (auto& m : avail) m_members.push_back(std::move(m));
		for (auto& q : m_squads)
			for (auto& [id, name] : q.members)
				for (const auto& m : m_members)
					if (m.id == id && !m.name.empty()) name = m.name;
		FixSelection();
		Watch();
	}

	void App::Watch()
	{
		std::set<uint32_t> down;
		const Member*      worst = nullptr;
		for (const auto& m : m_members) {
			if (!m.active) continue;
			if (m.cond == Condition::kDown) down.insert(m.id);
			if (m.cond == Condition::kDown || m.cond == Condition::kCritical)
				if (!worst || (m.cond == Condition::kDown && worst->cond != Condition::kDown)) worst = &m;
		}
		if (m_settings.notifyDown)
			for (const auto id : down)
				if (!m_down.count(id))
					for (const auto& m : m_members)
						if (m.id == id) m_host.Notify("Squad Link", m.name + T(" ist kampfunfähig", " is down"));
		m_down = std::move(down);

		std::string widget;
		if (m_settings.widget && worst)
			widget = worst->name + (worst->cond == Condition::kDown ? T(" kampfunfähig", " down") : T(" kritisch", " critical"));
		if (widget != m_widget) {
			m_widget = widget;
			m_host.SetWidget(widget);
		}
	}

	// ---- rows and selection ----

	int App::SquadOf(uint32_t a_id) const
	{
		for (int i = 0; i < int(m_squads.size()); ++i)
			for (const auto& [id, name] : m_squads[std::size_t(i)].members)
				if (id == a_id) return i;
		return -1;
	}

	bool App::SquadActive(int a_squad) const
	{
		if (a_squad < 0 || a_squad >= int(m_squads.size())) return false;
		for (const auto& m : m_members)
			if (m.active && SquadOf(m.id) == a_squad) return true;
		return false;
	}

	std::vector<App::ListRow> App::TabRows() const
	{
		std::vector<ListRow> rows;
		auto head = [&](std::string a_label, int a_count, int a_tint) {
			ListRow r;
			r.label = std::move(a_label), r.count = a_count, r.tint = a_tint;
			rows.push_back(std::move(r));
		};
		auto member = [&](int i) {
			ListRow r;
			r.kind = ListRow::kMember, r.index = i;
			rows.push_back(r);
		};
		if (m_tab == kTabActive) {
			// grouped by squad (in the squads' order), then those in none, then quest followers; no headings while
			// everyone is in no squad
			std::vector<std::vector<int>> by(m_squads.size() + 2);
			const std::size_t             none = m_squads.size(), quest = m_squads.size() + 1;
			int                           total = 0;
			for (int i = 0; i < int(m_members.size()); ++i) {
				const Member& m = m_members[std::size_t(i)];
				if (!m.active) continue;
				const int q = m.temporary ? -2 : SquadOf(m.id);
				by[q == -2 ? quest : q < 0 ? none : std::size_t(q)].push_back(i);
				++total;
			}
			const bool grouped = int(by[none].size()) < total;
			for (std::size_t q = 0; q < by.size(); ++q) {
				if (by[q].empty()) continue;
				if (grouped) {
					if (q < m_squads.size()) head(Upper(m_squads[q].name), int(by[q].size()), m_squads[q].color);
					else if (q == none) head(T("OHNE TRUPP", "NO SQUAD"), int(by[q].size()), -1);
					else head(T("QUEST-BEGLEITER", "QUEST FOLLOWERS"), int(by[q].size()), -1);
				}
				for (const int i : by[q]) member(i);
			}
		} else if (m_tab == kTabAvailable) {
			for (const Group g : { Group::kConstellation, Group::kCrew }) {
				std::vector<int> v;
				for (int i = 0; i < int(m_members.size()); ++i)
					if (!m_members[std::size_t(i)].active && m_members[std::size_t(i)].group == g) v.push_back(i);
				if (v.empty()) continue;
				head(g == Group::kConstellation ? "CONSTELLATION" : "CREW", int(v.size()), g == Group::kConstellation ? kTintConstellation : kTintCrew);
				for (const int i : v) member(i);
			}
		} else {
			// active squads, then the saved ones, then a new one
			for (const bool act : { true, false }) {
				std::vector<int> v;
				for (int i = 0; i < int(m_squads.size()); ++i)
					if (SquadActive(i) == act) v.push_back(i);
				if (v.empty()) continue;
				head(act ? T("AKTIV", "ACTIVE") : T("GESPEICHERT", "SAVED"), int(v.size()), act ? kTintActive : -1);
				for (const int i : v) {
					ListRow r;
					r.kind = ListRow::kSquad, r.index = i;
					rows.push_back(r);
				}
			}
			if (int(m_squads.size()) < kMaxSquads) {
				ListRow r;
				r.kind = ListRow::kNewSquad;
				rows.push_back(r);
			}
		}
		return rows;
	}

	bool App::IsSelected(const ListRow& r) const
	{
		switch (r.kind) {
		case ListRow::kMember: return m_members[std::size_t(r.index)].id == m_selId;
		case ListRow::kSquad: return m_squadSel == r.index;
		case ListRow::kNewSquad: return m_squadSel == int(m_squads.size());
		default: return false;
		}
	}

	void App::Select(const ListRow& r)
	{
		if (r.kind == ListRow::kMember) m_selId = m_members[std::size_t(r.index)].id;
		else if (r.kind == ListRow::kSquad) m_squadSel = r.index;
		else if (r.kind == ListRow::kNewSquad) m_squadSel = int(m_squads.size());
	}

	const Member* App::Selected() const
	{
		if (m_tab == kTabSquads) return nullptr;
		for (const auto& m : m_members)
			if (m.id == m_selId) return &m;
		return nullptr;
	}

	void App::FixSelection()
	{
		const auto rows = TabRows();
		for (const auto& r : rows)
			if (r.kind != ListRow::kHeading && IsSelected(r)) return;
		if (m_tab == kTabSquads) m_squadSel = -1;
		else m_selId = 0;
		for (const auto& r : rows)
			if (r.kind != ListRow::kHeading) {
				Select(r);
				return;
			}
		m_menu = false;
	}

	// ---- commands ----

	std::string App::CmdLabel(Cmd a_cmd, bool a_squad) const
	{
		switch (a_cmd) {
		case Cmd::kFollow: return T("Folgen", "Follow");
		case Cmd::kHold: return T("Position halten", "Hold position");
		case Cmd::kRally: return a_squad ? T("Sammeln", "Rally") : T("Herbeirufen", "Summon");
		case Cmd::kInventory: return T("Inventar", "Inventory");
		case Cmd::kMain: return T("Als Hauptbegleiter", "Make main companion");
		case Cmd::kFix: return T("Folgen reparieren", "Fix following");
		case Cmd::kDismiss: return a_squad ? T("Alle entlassen", "Dismiss all") : T("Entlassen", "Dismiss");
		case Cmd::kHire: return T("Aktivieren", "Activate");
		case Cmd::kAffinity: return T("Affinität +", "Affinity +");
		default: return "";
		}
	}

	std::vector<App::Item> App::SquadItems() const
	{
		std::vector<Item> v;
		// only the commands set up in the ini
		for (const Cmd c : { Cmd::kFollow, Cmd::kHold, Cmd::kRally, Cmd::kAffinity, Cmd::kDismiss })
			if (m_config.HasSquad(c)) {
				const Glyph g = c == Cmd::kFollow ? Glyph::kFollow : c == Cmd::kHold ? Glyph::kHold : c == Cmd::kRally ? Glyph::kSummon :
				                c == Cmd::kDismiss ? Glyph::kMinus : Glyph::kNone;
				v.push_back({ c, CmdLabel(c, true), true, c == Cmd::kDismiss, false, kActCmd, g });
			}
		return v;
	}

	std::vector<App::Item> App::MemberItems(const Member& m) const
	{
		// only the commands set up in the ini
		std::vector<Item> v;
		const bool        con = m.group == Group::kConstellation;
		auto              add = [&](Cmd c, bool a_enabled = true, bool a_danger = false) {
            if (!m_config.Has(c)) return;
            const Glyph g = c == Cmd::kFollow ? Glyph::kFollow : c == Cmd::kHold ? Glyph::kHold : c == Cmd::kRally ? Glyph::kSummon :
                            c == Cmd::kInventory ? Glyph::kInventory : c == Cmd::kHire ? Glyph::kPlus : c == Cmd::kDismiss ? Glyph::kMinus : Glyph::kNone;
            v.push_back({ c, CmdLabel(c, false), a_enabled, a_danger, c == Cmd::kHire, kActCmd, g });
		};
		Item assign;
		assign.act = kActAssign;
		assign.label = AssignLabel();
		if (m.temporary) {
			// a quest follower: the quest decides where they go; no orders that could break it, no squad, no dismissing
			add(Cmd::kRally);
			add(Cmd::kInventory);
		} else if (m.active) {
			// both, the current state's opposite first (the game's follower state can lag behind)
			add(m.holding ? Cmd::kFollow : Cmd::kHold);
			add(m.holding ? Cmd::kHold : Cmd::kFollow);
			add(Cmd::kRally);
			add(Cmd::kInventory);
			v.push_back(assign);
			if (con && m.id != m_main) add(Cmd::kMain);
			add(Cmd::kDismiss, true, true);
		} else {
			add(Cmd::kHire, !m.locked);
			add(Cmd::kRally, !m.locked);
			v.push_back(assign);
			if (con && m.id != m_main) add(Cmd::kMain, !m.locked);
		}
		return v;
	}

	// ---- squads ----

	std::string App::AssignLabel() const
	{
		std::string pick = m_assignPick == -2                                             ? T("+ Neuer Trupp", "+ New squad")
		                 : m_assignPick >= 0 && m_assignPick < int(m_squads.size()) ? m_squads[std::size_t(m_assignPick)].name
		                                                                                   : T("Keiner", "None");
		return T("Trupp:", "Squad:") + std::string("   \xE2\x80\xB9  ") + pick + "  \xE2\x80\xBA";
	}

	void App::Assign(uint32_t a_id, int a_squad)
	{
		std::string name;
		for (const auto& m : m_members)
			if (m.id == a_id) name = m.name;
		for (auto& q : m_squads)
			q.members.erase(std::remove_if(q.members.begin(), q.members.end(), [&](const auto& p) { return p.first == a_id; }), q.members.end());
		if (a_squad >= 0 && a_squad < int(m_squads.size())) m_squads[std::size_t(a_squad)].members.push_back({ a_id, name });
		SaveCharacter();
	}

	int App::NewSquad()
	{
		if (int(m_squads.size()) >= kMaxSquads) return -1;
		SavedSquad q;
		// the first free name and colour
		for (const char* n : kSquadNames)
			if (std::none_of(m_squads.begin(), m_squads.end(), [&](const SavedSquad& o) { return Lower(FirstName(o.name)) == Lower(n); })) {
				q.name = n;
				break;
			}
		if (q.name.empty()) q.name = T("Trupp ", "Squad ") + std::to_string(m_squads.size() + 1);
		for (int c = 0; c < kMaxSquads; ++c)
			if (std::none_of(m_squads.begin(), m_squads.end(), [&](const SavedSquad& o) { return o.color == c; })) {
				q.color = c;
				break;
			}
		m_squads.push_back(std::move(q));
		SaveCharacter();
		return int(m_squads.size()) - 1;
	}

	void App::Rename(int a_squad)
	{
		if (a_squad < 0 || a_squad >= int(m_squads.size())) return;
		// the controller: the phone's keyboard; the PC keyboard: typed right here (every character, the game's controls
		// off meanwhile). Automatic: a controller button is still held from the Enter that got here
		const bool pad = m_settings.textInput == 1 || (m_settings.textInput == 0 && m_host.PadButtons() != 0);
		if (pad) {
			m_host.Keyboard("rename:" + std::to_string(a_squad), T("Name des Trupps", "The squad's name"), m_squads[std::size_t(a_squad)].name, 20);
			return;
		}
		m_typing = true;
		m_typingSquad = a_squad;
		m_typed = m_squads[std::size_t(a_squad)].name;
		m_menu = false;
		if (!m_host.Capture(true)) m_host.Log("typing: the phone's own keys stay on");
		m_host.TakeTyped();  // keys already on their way belong to what came before
		m_host.SetTimer("type", 30, true);
		Redraw();
	}

	void App::StopTyping(bool a_keep)
	{
		if (!m_typing) return;
		m_typing = false;
		m_host.SetTimer("type", 0, false);
		m_host.Capture(false);
		const std::string name = Trim(m_typed);
		if (a_keep && !name.empty() && m_typingSquad >= 0 && m_typingSquad < int(m_squads.size())) {
			m_squads[std::size_t(m_typingSquad)].name = name;
			SaveCharacter();
			m_host.Sound("ok");
		} else m_host.Sound("back");
		m_typingSquad = -1;
		Redraw();
	}

	void App::OnTyped(const Typed& t)
	{
		auto codePoints = [](const std::string& a_s) {
			int n = 0;
			for (const char ch : a_s) n += (uint8_t(ch) & 0xC0) != 0x80 ? 1 : 0;
			return n;
		};
		switch (t.kind) {
		case Typed::kChar:
			for (const char ch : t.text)
				if (uint8_t(ch) < 0x20) return;  // no control characters
			if (codePoints(m_typed) + codePoints(t.text) <= 24) m_typed += t.text;
			break;
		case Typed::kBackspace:
			while (!m_typed.empty() && (uint8_t(m_typed.back()) & 0xC0) == 0x80) m_typed.pop_back();
			if (!m_typed.empty()) m_typed.pop_back();
			if (t.ctrl) m_typed.clear();
			break;
		case Typed::kEnter: StopTyping(true); return;
		case Typed::kEscape: StopTyping(false); return;
		default: return;
		}
	}

	std::vector<App::Item> App::SquadMenuItems(int a_squad) const
	{
		std::vector<Item> v;
		if (a_squad < 0 || a_squad >= int(m_squads.size())) return v;
		const SavedSquad& q = m_squads[std::size_t(a_squad)];
		auto cmd = [&](Cmd c, Glyph g) {
			if (m_config.Has(c)) v.push_back({ c, CmdLabel(c, false), true, false, false, kActCmd, g });
		};
		if (SquadActive(a_squad)) {
			cmd(Cmd::kFollow, Glyph::kFollow);
			cmd(Cmd::kHold, Glyph::kHold);
			cmd(Cmd::kRally, Glyph::kSummon);
			v.push_back({ Cmd::kCount, T("Umbenennen", "Rename"), true, false, false, kActRename });
			if (m_config.Has(Cmd::kDismiss)) v.push_back({ Cmd::kDismiss, T("Deaktivieren", "Deactivate"), true, true, false, kActDeactivate, Glyph::kMinus });
		} else {
			if (m_config.Has(Cmd::kHire))
				v.push_back({ Cmd::kHire, T("Aktivieren", "Activate"), !q.members.empty(), false, true, kActActivate, Glyph::kPlus });
			v.push_back({ Cmd::kCount, T("Umbenennen", "Rename"), true, false, false, kActRename });
			v.push_back({ Cmd::kCount, T("Löschen", "Delete"), true, true, false, kActDelete, Glyph::kMinus });
		}
		return v;
	}

	void App::RunGroup(Cmd a_cmd, const std::vector<uint32_t>& a_ids)
	{
		if (a_ids.empty()) return;
		if (!m_config.Has(a_cmd)) {
			NotSetUp(a_cmd);
			return;
		}
		std::vector<std::string> lines;
		for (const auto id : a_ids) {
			Config::Target who{ id, {} };
			for (const auto& m : m_members)
				if (m.id == id) who.name = m.name;
			for (auto& l : m_config.Lines(a_cmd, who)) lines.push_back(std::move(l));
			// activating: everyone comes over too
			if (a_cmd == Cmd::kHire && m_config.Has(Cmd::kRally))
				for (auto& l : m_config.Lines(Cmd::kRally, who)) lines.push_back(std::move(l));
		}
		if (!RunLines(lines)) return;
		m_host.Sound("ok");
		for (const auto id : a_ids) {
			if (a_cmd == Cmd::kHold) m_holding.insert(id);
			if (a_cmd == Cmd::kFollow || a_cmd == Cmd::kHire || a_cmd == Cmd::kDismiss) m_holding.erase(id);
			if (a_cmd == Cmd::kHire) m_recruited.insert(id), m_temporary.erase(id);
			if (a_cmd == Cmd::kDismiss && m_main == id) m_main = 0;
		}
		SaveCharacter();
	}

	void App::RunSquadItem(const Item& a_item, int a_squad)
	{
		if (a_squad < 0 || a_squad >= int(m_squads.size())) return;
		const SavedSquad& q = m_squads[std::size_t(a_squad)];
		std::vector<uint32_t> along, away;
		for (const auto& [id, name] : q.members)
			for (const auto& m : m_members)
				if (m.id == id) {
					if (m.active && (!m.temporary || a_item.cmd == Cmd::kRally)) along.push_back(id);
					else if (!m.locked && !m.dead) away.push_back(id);
				}
		switch (a_item.act) {
		case kActCmd: RunGroup(a_item.cmd, along); break;
		case kActDeactivate: RunGroup(Cmd::kDismiss, along); break;
		case kActActivate:
			if (away.empty()) {
				m_host.Sound("back");  // nobody to bring (locked in for missions or not met)
				return;
			}
			RunGroup(Cmd::kHire, away);
			break;
		case kActRename:
			m_menu = false;
			Rename(a_squad);
			Redraw();
			return;
		case kActDelete:
			m_squads.erase(m_squads.begin() + a_squad);
			SaveCharacter();
			m_host.Sound("ok");
			break;
		default: return;
		}
		m_menu = false;
		Refresh();
		FixSelection();
		Redraw();
	}

	void App::NotSetUp(Cmd a_cmd)
	{
		m_host.Sound("back");
		m_host.Dialog("info", T("Noch nicht eingerichtet", "Not set up yet"),
			T("Für diesen Befehl steht noch kein Eintrag in Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini (Abschnitt [commands], Schlüssel ",
				"There is no entry for this command in Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini yet (section [commands], key ") +
				CmdKey(a_cmd) + T("). Dort die Funktion von „The Gang's All Here“ eintragen.", "). Put the function of The Gang's All Here there."),
			"OK", "");
	}

	bool App::RunLines(const std::vector<std::string>& a_lines)
	{
		std::vector<std::string> ready;
		for (const auto& l : a_lines) {
			std::string r = Config::Resolve(
				l, [this](const std::string& a_edid, uint32_t& a_id) { return m_host.FormId(a_edid, a_id); },
				[this](const std::string& a_edid, float& a_v) { return m_host.GlobalValue(a_edid, a_v); });
			if (r.empty()) {
				m_host.Log("cannot run (a quest is missing): " + l);
				m_host.Sound("back");
				m_host.Dialog("info", T("Befehl nicht möglich", "Command not possible"),
					T("Eine Quest dafür fehlt im Spiel. Ist „The Gang's All Here“ installiert? Die Zeile steht in "
					  "Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini.",
						"A quest it needs is missing. Is The Gang's All Here installed? The line is in "
						"Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini."),
					"OK", "");
				return false;
			}
			ready.push_back(std::move(r));
		}
		for (const auto& r : ready) m_host.Console(r);
		return true;
	}

	void App::RunMember(Cmd a_cmd, uint32_t a_id)
	{
		Config::Target who{ a_id, {} };
		for (const auto& m : m_members)
			if (m.id == a_id) who.name = m.name;
		const auto lines = m_config.Lines(a_cmd, who);
		if (lines.empty()) {
			NotSetUp(a_cmd);
			return;
		}
		if (!RunLines(lines)) return;
		m_host.Sound("ok");
		switch (a_cmd) {
		case Cmd::kHold: m_holding.insert(a_id); break;
		case Cmd::kFollow:
		case Cmd::kHire: m_holding.erase(a_id); break;
		case Cmd::kDismiss:
			m_holding.erase(a_id);
			if (m_main == a_id) m_main = 0;
			break;
		case Cmd::kMain: m_main = a_id; break;
		default: break;
		}
		SaveCharacter();
		m_menu = false;
		Refresh();
		Redraw();
	}

	void App::RunSquad(Cmd a_cmd)
	{
		std::vector<uint32_t>       ids;
		std::vector<Config::Target> who;
		for (const auto& m : m_members)
			if (m.active && (!m.temporary || a_cmd == Cmd::kRally)) ids.push_back(m.id), who.push_back({ m.id, m.name });
		if (ids.empty()) return;
		const auto lines = m_config.SquadLines(a_cmd, who);
		if (!m_config.HasSquad(a_cmd)) {
			NotSetUp(a_cmd);
			return;
		}
		if (!RunLines(lines)) return;
		m_host.Sound("ok");
		for (const auto id : ids) {
			if (a_cmd == Cmd::kHold) m_holding.insert(id);
			if (a_cmd == Cmd::kFollow || a_cmd == Cmd::kDismiss) m_holding.erase(id);
		}
		if (a_cmd == Cmd::kDismiss) m_main = 0;
		SaveCharacter();
		Refresh();
		Redraw();
	}

	// ---- events ----

	int App::OnEvent(const Event& ev)
	{
		switch (ev.type) {
		case kOpen:
			m_shown = true;
			m_pageSet = false;
			m_menu = false;
			if (!m_charLoaded && !LoadCharacter()) {
				m_view = ev.target == "settings" ? View::kSettings : View::kNoCharacter;
				m_settingsFromPhone = ev.target == "settings";
				Show();
				return 0;
			}
			m_settingsFromPhone = ev.target == "settings";
			m_fixDone = false;
			m_view = m_settingsFromPhone ? View::kSettings : View::kSquad;
			m_host.Fetch("crew", "crew");
			m_host.Roster(m_roster);
			Refresh();
			m_host.SetTimer("tick", 1000, true);
			m_host.SetTimer("anim", 50, true);  // the heart monitor (20 pictures a second) and running names
			Show();
			return 0;
		case kClose:
			StopTyping(false);
			m_shown = false;
			m_menu = false;
			m_host.SetTimer("tick", 0, false);
			m_host.SetTimer("anim", 0, false);
			return 0;
		case kKeyEvent:
			switch (m_view) {
			case View::kSquad: return m_typing ? 1 : SquadKey(ev.key);  // typing: the PC keyboard goes to the name
			case View::kSettings: return SettingsKey(ev.key);
			default: return 0;
			}
		case kTimer:
			if (ev.target == "tick" && m_shown) {
				if (++m_ticks % 10 == 0) {
					m_host.Fetch("crew", "crew");
					m_host.Roster(m_roster);
				}
				Refresh();
				Redraw();
			} else if (ev.target == "anim" && m_shown) {
				++m_anim;
				if (m_view == View::kSquad) Redraw();
			} else if (ev.target == "type" && m_typing) {
				for (const auto& t : m_host.TakeTyped()) {
					OnTyped(t);
					if (!m_typing) break;
				}
				if (m_typing && (m_host.PadButtons() & kPadB)) StopTyping(false);
			} else if (ev.target == "watch" && !m_shown && m_charLoaded) {
				Refresh();
			}
			return 0;
		case kFetch:
			if (ev.target == "crew" && ev.value == 1) {
				m_crew = ParseCrew(ev.text);
				Refresh();
				if (m_shown) Redraw();
			}
			return 0;
		case kText:
			// a squad's new name from the keyboard (A-Z, 0-9, space)
			if (ev.target.rfind("rename:", 0) == 0 && ev.value == 1) {
				const int q = std::atoi(ev.target.c_str() + 7);
				const std::string name = Trim(ev.text);
				if (q >= 0 && q < int(m_squads.size()) && !name.empty()) {
					// the keyboard types capitals: "ALPHA TEAM" -> "Alpha Team"
					std::string nice;
					bool        start = true;
					for (const char ch : name) {
						nice += start || !(ch >= 'A' && ch <= 'Z') ? ch : char(ch - 'A' + 'a');
						start = ch == ' ';
					}
					m_squads[std::size_t(q)].name = nice;
					SaveCharacter();
				}
				if (m_shown) Redraw();
			}
			return 0;
		case kDialog:
			if (ev.value == 0 && ev.target == "dismiss" && m_pending) RunMember(Cmd::kDismiss, m_pending);
			else if (ev.value == 0 && ev.target == "dismiss_all") RunSquad(Cmd::kDismiss);
			m_pending = 0;
			return 0;
		case kLanguage:
			if (m_shown) Show();
			return 0;
		default: return 0;
		}
	}

	void App::OnGameLoad()
	{
		// another save: maybe another character
		StopTyping(false);
		m_charLoaded = false;
		m_members.clear();
		m_crew.clear();
		m_roster.clear();
		m_down.clear();
		m_menu = false;
		m_selId = 0;
	}

	int App::MenuKey(int a_key)
	{
		const Member*     sel = m_squadMenu ? nullptr : Selected();
		std::vector<Item> items;
		if (m_squadMenu) items = SquadMenuItems(m_squadSel);
		else if (sel) items = MemberItems(*sel);
		if (items.empty()) {
			m_menu = false;
			Redraw();
			return 1;
		}
		m_menuSel = std::clamp(m_menuSel, 0, int(items.size()) - 1);
		const Item& it = items[std::size_t(m_menuSel)];
		switch (a_key) {
		case kUp: m_menuSel = (m_menuSel + int(items.size()) - 1) % int(items.size()); break;
		case kDown: m_menuSel = (m_menuSel + 1) % int(items.size()); break;
		case kLeft:
		case kRight: {
			if (it.act != kActAssign || !sel) return 1;
			// none, the squads, a new one (while there is room); a squad is taken at once
			std::vector<int> picks = { -1 };
			for (int i = 0; i < int(m_squads.size()); ++i) picks.push_back(i);
			if (int(m_squads.size()) < kMaxSquads) picks.push_back(-2);
			int at = int(std::find(picks.begin(), picks.end(), m_assignPick) - picks.begin());
			if (at >= int(picks.size())) at = 0;
			at = (at + (a_key == kLeft ? -1 : 1) + int(picks.size())) % int(picks.size());
			m_assignPick = picks[std::size_t(at)];
			if (m_assignPick != -2) Assign(sel->id, m_assignPick);
			break;
		}
		case kEnter: {
			if (!it.enabled) {
				m_host.Sound("back");  // locked in for a mission
				return 1;
			}
			if (m_squadMenu) {
				RunSquadItem(it, m_squadSel);
				return 1;
			}
			if (it.act == kActAssign) {
				if (m_assignPick == -2) {
					// a new squad with this member, then its name
					const int q = NewSquad();
					if (q >= 0) {
						Assign(sel->id, q);
						m_assignPick = q;
						m_host.Sound("ok");
						Rename(q);
					}
				}
				m_menu = false;
				break;
			}
			RunMember(it.cmd, sel->id);
			return 1;
		}
		case kBack: m_menu = false; break;
		default: return 1;
		}
		m_host.Sound("move");
		Redraw();
		return 1;
	}

	int App::SquadKey(int a_key)
	{
		if (m_menu) return MenuKey(a_key);

		const auto       rows = TabRows();
		std::vector<int> pick;  // positions of the rows that can be selected
		int              cur = -1;
		for (int i = 0; i < int(rows.size()); ++i)
			if (rows[std::size_t(i)].kind != ListRow::kHeading) {
				if (IsSelected(rows[std::size_t(i)])) cur = int(pick.size());
				pick.push_back(i);
			}

		if (m_button >= 0) {
			// the squad's commands, then the settings button (index items.size())
			const auto items = SquadItems();
			const int  last = int(items.size());
			m_button = std::min(m_button, last);
			switch (a_key) {
			case kLeft: m_button = std::max(0, m_button - 1); break;
			case kRight: m_button = std::min(last, m_button + 1); break;
			case kDown:
				m_button = -1;  // to the list, even an empty one: left / right there switch the pages
				break;
			case kUp: return 1;
			case kEnter: {
				if (m_button == last) {
					m_view = View::kSettings;
					m_settingsFromPhone = false;
					m_settingsSel = 0;
					m_fixDone = false;
					m_host.Sound("ok");
					Redraw();
					return 1;
				}
				const Item& it = items[std::size_t(m_button)];
				if (!it.enabled) {
					NotSetUp(it.cmd);
					return 1;
				}
				if (it.cmd == Cmd::kDismiss) {
					int n = 0;
					for (const auto& m : m_members) n += m.active && !m.temporary ? 1 : 0;
					if (!n) return 1;
					m_host.Dialog("dismiss_all", T("Alle entlassen?", "Dismiss everyone?"),
						std::to_string(n) + T(" Mitglieder werden entlassen.", " members will be dismissed."), T("Entlassen", "Dismiss"),
						T("Abbrechen", "Cancel"));
					return 1;
				}
				RunSquad(it.cmd);
				return 1;
			}
			default: return 0;  // Back: leave the app
			}
			m_host.Sound("move");
			Redraw();
			return 1;
		}

		switch (a_key) {
		case kUp:
			if (cur <= 0) m_button = 0;  // the squad's commands (or only the settings button)
			else Select(rows[std::size_t(pick[std::size_t(cur - 1)])]);
			break;
		case kDown:
			if (cur + 1 < int(pick.size())) Select(rows[std::size_t(pick[std::size_t(cur + 1)])]);
			else return 1;
			break;
		case kLeft:
		case kRight:
			m_tab = (m_tab + (a_key == kLeft ? kTabCount - 1 : 1)) % kTabCount;
			FixSelection();
			break;
		case kEnter: {
			if (m_tab == kTabSquads) {
				if (m_squadSel == int(m_squads.size())) {
					// a new squad: everyone along who is in none, then its name
					const int q = NewSquad();
					if (q < 0) return 1;
					for (const auto& m : m_members)
						if (m.active && !m.temporary && SquadOf(m.id) < 0) m_squads[std::size_t(q)].members.push_back({ m.id, m.name });
					SaveCharacter();
					m_squadSel = q;
					m_host.Sound("ok");
					Rename(q);
					Redraw();
					return 1;
				}
				if (SquadMenuItems(m_squadSel).empty()) return 1;
				m_squadMenu = true;
				m_menu = true;
				m_menuSel = 0;
				break;
			}
			const Member* sel = Selected();
			if (!sel || MemberItems(*sel).empty()) return 1;
			m_squadMenu = false;
			m_assignPick = SquadOf(sel->id);
			m_menu = true;
			m_menuSel = 0;
			break;
		}
		default: return 0;  // Back: leave the app
		}
		m_host.Sound("move");
		Redraw();
		return 1;
	}

	bool App::FixRow() const { return m_charLoaded && m_config.Has(Cmd::kFix); }

	int App::SettingsKey(int a_key)
	{
		const int probeRow = FixRow() ? 5 : 4, rows = probeRow + 1;
		if (m_settingsSel >= rows) m_settingsSel = 0;
		switch (a_key) {
		case kUp: m_settingsSel = (m_settingsSel + rows - 1) % rows; m_fixDone = false; break;
		case kDown: m_settingsSel = (m_settingsSel + 1) % rows; m_fixDone = false; break;
		case kLeft:
		case kRight:
		case kEnter: {
			if (m_settingsSel == probeRow) {
				// test for the tactical map: record the surroundings (reads only)
				if (a_key != kEnter) return 1;
				const std::string r = m_host.Probe();
				m_probeResult = r.empty() ? T("Fehlgeschlagen (siehe Log)", "Failed (see the log)") : r.substr(0, r.find(' ')) + T(" Objekte gespeichert", " objects saved");
				m_host.Log("probe: " + (r.empty() ? std::string("failed") : r));
				m_host.Sound("ok");
				Redraw();
				return 1;
			}
			if (m_settingsSel == 4) {
				// fix following: the TGAH repair for everyone in the squad
				if (a_key != kEnter) return 1;
				const bool any = std::any_of(m_members.begin(), m_members.end(), [](const Member& m) { return m.active; });
				if (!any) return 1;
				RunSquad(Cmd::kFix);
				m_fixDone = true;
				Redraw();
				return 1;
			}
			if (m_settingsSel == 0) m_settings.language = m_settings.language == 1 ? 2 : 1;
			else if (m_settingsSel == 1) m_settings.widget = !m_settings.widget;
			else if (m_settingsSel == 2) m_settings.notifyDown = !m_settings.notifyDown;
			else m_settings.textInput = (m_settings.textInput + (a_key == kLeft ? 2 : 1)) % 3;
			const std::string s = m_settings.Save();
			m_host.StoreSet(kGlobal, "settings", &s);
			if (m_settingsSel == 1 && !m_settings.widget) {
				m_widget.clear();
				m_host.SetWidget("");
			}
			break;
		}
		case kBack:
			if (m_settingsFromPhone || !m_charLoaded) return 0;
			m_view = View::kSquad;
			break;
		default: return 0;
		}
		m_host.Sound("move");
		Redraw();
		return 1;
	}

	// ---- drawing ----

	void App::Show()
	{
		if (!m_pageSet) {
			// the whole page is our picture; the phone sends us every key
			m_host.SetPage("{ \"id\": \"squad\", \"canvas\": \"mem:screen\", \"blocks\": [] }");
			m_pageSet = true;
		}
		Redraw();
	}

	Image App::Avatar(const std::string& a_name, int a_w, int a_h)
	{
		const auto it = m_avatars.find(a_name);
		if (it != m_avatars.end()) return it->second;
		Image img;
		// avatars\<name>.png / .jpg: "sarah morgan", "sarah_morgan", "sarah-morgan", "sarahmorgan" or the first name
		const std::string        low = Lower(Trim(a_name));
		std::vector<std::string> stems = { low };
		auto                     joined = [&](const char* sep) {
            std::string out;
            for (const auto& w : Split(low, ' '))
                if (!w.empty()) out += (out.empty() ? "" : sep) + w;
            return out;
		};
		stems.push_back(joined("_"));
		stems.push_back(joined("-"));
		stems.push_back(joined(""));
		stems.push_back(Split(low, ' ').front());
		const auto dir = PathFromUtf8(m_host.DataDir()) / "StarPhoneSquadLink" / "avatars";
		for (const auto& stem : stems) {
			for (const char* ext : { ".png", ".jpg", ".jpeg" }) {
				const auto bytes = ReadFile(dir / PathFromUtf8(stem + ext), 16u << 20);
				if (bytes && DecodeFit(*bytes, a_w * 2, a_h * 2, img)) {
					m_host.Log("avatar for " + a_name + ": " + stem + ext);
					m_avatars[a_name] = img;
					return img;
				}
			}
		}
		m_avatars[a_name] = img;
		return img;
	}

	void App::Redraw()
	{
		if (!m_shown) return;
		int w = 0, h = 0;
		m_host.CanvasSize(w, h);
		w = std::clamp(w, 64, 2048);
		h = std::clamp(h, 64, 2048);
		const std::string      back = T("Rücktaste", "Backspace");
		std::function<Image()> draw;

		if (m_view == View::kNoCharacter) {
			MessageScene s;
			s.header = "SquadLink";
			s.title = T("Kein Charakter geladen", "No character loaded");
			s.text = T("Lade einen Spielstand, dann zeigt Squad Link deinen Trupp.", "Load a save and Squad Link shows your squad.");
			s.prompts = { { back, T("Zurück", "Back") } };
			draw = [s, w, h]() { return DrawMessage(s, w, h); };
		} else if (m_view == View::kSettings) {
			SettingsScene s;
			s.header = "SquadLink";
			s.rows = { { T("Sprache", "Language"), m_settings.language == 1 ? "Deutsch" : "English" },
				{ T("Warnzeile auf dem Startbildschirm", "Warning line on the home screen"), m_settings.widget ? T("An", "On") : T("Aus", "Off") },
				{ T("Push-Benachrichtigung bei Kampfunfähigkeit", "Push notification when someone is down"), m_settings.notifyDown ? T("An", "On") : T("Aus", "Off") },
				{ T("Texteingabe (Trupp-Namen)", "Text input (squad names)"),
					m_settings.textInput == 1 ? "Controller" : m_settings.textInput == 2 ? T("Tastatur", "Keyboard") : T("Automatisch", "Automatic") } };
			s.hints = { T("Sprache der App.", "The app's language."),
				T("Solange jemand im Trupp kritisch oder kampfunfähig ist, zeigt der Startbildschirm des Handys eine Warnzeile, z. B. „Sam Coe kritisch“. Auch wenn Squad Link nicht offen ist.",
					"While someone in the squad is critical or down, the phone's home screen shows a warning line, e.g. \"Sam Coe critical\". Even when Squad Link is closed."),
				T("Einmalige Benachrichtigung des Handys, sobald jemand im Trupp kampfunfähig wird.",
					"A one-time phone notification as soon as someone in the squad goes down."),
				T("Controller: die Bildschirmtastatur des Handys. Tastatur: direkt tippen, alle Zeichen, das Spiel steht solange still. Automatisch: je nachdem, womit du bestätigst.",
					"Controller: the phone's on-screen keyboard. Keyboard: type right away, every character, the game holds still meanwhile. Automatic: whichever you confirm with."),
				T("Die Reparatur aus dem TGAH-Terminal für alle im Trupp: hilft, wenn jemand hängen bleibt oder trotz Befehl nicht mehr folgt.",
					"The TGAH terminal's repair for everyone in the squad: helps when someone gets stuck or stops following.") };
			if (FixRow()) {
				const bool any = std::any_of(m_members.begin(), m_members.end(), [](const Member& m) { return m.active; });
				s.actionRow = int(s.rows.size());
				s.rows.push_back({ T("Folgen reparieren (ganzer Trupp)", "Fix following (whole squad)"),
					!any ? T("Niemand im Trupp", "Nobody in the squad") : m_fixDone ? T("Erledigt", "Done") : T("Ausführen", "Run") });
			}
			s.hints.resize(s.rows.size());
			s.hints.push_back(T("Nur für den Kartentest: schreibt alle Objekte in deiner Nähe mit Position und Größe in eine Datei unter Data\\SFSE\\Plugins\\StarPhoneSquadLink\\probe. Ändert nichts im Spiel.",
				"For the map test only: writes every object near you with position and size to a file under Data\\SFSE\\Plugins\\StarPhoneSquadLink\\probe. Changes nothing in the game."));
			if (s.actionRow < 0) s.actionRow = int(s.rows.size());  // (the draw marks one action row; the probe row gets Enter too)
			s.rows.push_back({ T("Umgebung aufzeichnen (Test)", "Record surroundings (test)"), m_probeResult.empty() ? T("Ausführen", "Run") : m_probeResult });
			s.sel = m_settingsSel;
			s.note = T("Befehle von „The Gang's All Here“: Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini", "Commands of The Gang's All Here: Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini") +
			         std::string("  \xC2\xB7  v") + kVersion;
			s.prompts = { { kArrowsUD, T("Wählen", "Select") }, { kArrowsLR, T("Ändern", "Change") }, { back, T("Zurück", "Back") } };
			if (s.sel == s.actionRow || s.sel == int(s.rows.size()) - 1) s.prompts[1] = { "Enter", T("Ausführen", "Run") };
			draw = [s, w, h]() { return DrawSettings(s, w, h); };
		} else {
			SquadScene s;
			s.header = "SquadLink";
			int active = 0, holding = 0;
			// the squad's members only: the game's combat flag of the player stays set after a fight (first test)
			bool anyCombat = false;
			for (const auto& m : m_members)
				if (m.active) {
					++active;
					holding += m.holding ? 1 : 0;
					anyCombat = anyCombat || m.combat;
				}
			s.right = std::to_string(active) + T(" aktiv", " active");
			if (holding) s.right += kDot + std::to_string(holding) + T(" hält Position", " holding");
			s.combat = anyCombat;
			s.combatLabel = T("IM KAMPF", "IN COMBAT");
			s.idleLabel = "STAND-BY";
			s.settingsLabel = T("Einstellungen", "Settings");  // a gear icon when the icon font has one
			s.squadLabel = T("ALLE AKTIVEN", "ALL ACTIVE");
			for (const auto& it : SquadItems()) s.buttons.push_back({ it.label, it.enabled && active > 0, it.danger, false, it.glyph });
			s.button = m_button;
			s.settingsSel = m_button >= 0 && m_button == int(SquadItems().size());
			s.tabs = { T("Aktiv", "Active") + std::string(" (") + std::to_string(active) + ")", T("Trupps", "Squads"), T("Verfügbar", "Available") };
			s.tab = m_tab;

			auto chipOf = [&](const Member& m) -> std::string {
				if (!m.active) return m.locked ? T("GESPERRT", "LOCKED") : T("BEREIT", "READY");
				switch (m.cond) {
				case Condition::kNominal: return "NOMINAL";
				case Condition::kCaution: return "CAUTION";
				case Condition::kCritical: return "CRITICAL";
				case Condition::kDown: return "DOWN";
				default: return "\xE2\x80\x94";
				}
			};
			auto subOf = [&](const Member& m) {
				std::string sub;
				if (m.active) {
					sub = m.temporary ? T("Quest-Begleiter", "Quest follower") : m.holding ? T("Hält Position", "Holding position") : T("Folgt", "Following");
					if (m.distance >= 0) sub += kDot + Meters(m.distance);
					else if (!m.where.empty()) sub += kDot + m.where;
					if (m.combat) sub += kDot + T("im Kampf", "in combat");
					if (m.id == m_main) sub += kDot + T("Hauptbegleiter", "Main companion");
				} else if (m.locked) {
					sub = T("Für eine Mission festgelegt", "Locked in for a mission");
				} else {
					sub = m.where.empty() ? T("Ort unbekannt", "Place unknown") : m.where;
				}
				return sub;
			};
			auto tintOf = [](int a_tint) -> std::pair<bool, Rgb> {
				if (a_tint == kTintConstellation) return { true, Rgb{ 243, 198, 62 } };
				if (a_tint == kTintCrew) return { true, Rgb{ 143, 180, 217 } };
				if (a_tint == kTintActive) return { true, Rgb{ 79, 194, 122 } };
				if (a_tint >= 0) return { true, SquadColor(a_tint) };
				return { false, Rgb{} };
			};
			// a squad's state: what its members along do
			auto squadState = [&](int q, int& a_along) {
				int follow = 0, hold = 0;
				for (const auto& m : m_members)
					if (m.active && SquadOf(m.id) == q) (m.holding ? hold : follow)++;
				a_along = follow + hold;
				if (!a_along) return std::string();
				return hold && follow ? T("Gemischt", "Mixed") : hold ? T("Hält Position", "Holding position") : T("Folgt", "Following");
			};

			const auto rows = TabRows();
			for (const auto& r : rows) {
				Row row;
				if (r.kind == ListRow::kHeading) {
					row.heading = true;
					row.name = r.label;
					row.count = std::to_string(r.count);
					std::tie(row.tinted, row.tint) = tintOf(r.tint);
				} else if (r.kind == ListRow::kMember) {
					const Member& m = m_members[std::size_t(r.index)];
					row.name = m.name;
					row.sub = subOf(m);
					row.cond = m.cond;
					row.active = m.active;
					row.locked = m.locked;
					row.combat = m.active && m.combat;
					row.chip = chipOf(m);
				} else if (r.kind == ListRow::kSquad) {
					const SavedSquad& q = m_squads[std::size_t(r.index)];
					int               along = 0;
					const std::string state = squadState(r.index, along);
					row.name = q.name;
					row.tinted = true;
					row.tint = SquadColor(q.color);
					row.cond = Condition::kNominal;
					row.active = along > 0;
					if (along) {
						row.sub = state + kDot + std::to_string(along) + "/" + std::to_string(q.members.size());
						row.chip = T("AKTIV", "ACTIVE");
					} else {
						for (std::size_t k = 0; k < q.members.size(); ++k) row.sub += (k ? ", " : "") + FirstName(q.members[k].second);
						if (q.members.empty()) row.sub = T("Noch leer", "Empty so far");
						row.chip = std::to_string(q.members.size());
					}
				} else {
					int free = 0;
					for (const auto& m : m_members) free += m.active && !m.temporary && SquadOf(m.id) < 0 ? 1 : 0;
					row.name = T("+ Neuer Trupp", "+ New squad");
					row.sub = free ? T("Mit allen Aktiven ohne Trupp", "With everyone active in no squad") : T("Mitglieder im Menü zuordnen", "Assign members in their menu");
					row.active = false;
				}
				if (r.kind != ListRow::kHeading && IsSelected(r) && m_button < 0) s.sel = int(s.rows.size());
				s.rows.push_back(std::move(row));
			}
			s.empty = m_tab == kTabActive    ? T("Niemand ist gerade dabei.", "Nobody is along right now.")
			        : m_tab == kTabAvailable ? T("Noch niemand angeheuert oder getroffen.", "Nobody hired or met yet.")
			                                 : "";

			int aw = 0, ah = 0;
			AvatarSize(w, h, aw, ah);
			if (m_tab == kTabSquads && m_squadSel >= 0 && m_squadSel < int(m_squads.size())) {
				// a squad: its members as tiles
				const SavedSquad& q = m_squads[std::size_t(m_squadSel)];
				Detail&           d = s.detail;
				int               along = 0;
				const std::string state = squadState(m_squadSel, along);
				d.show = true;
				d.squad = true;
				d.phase = m_anim / 2;
				d.name = q.name;
				d.tint = SquadColor(q.color);
				d.active = along > 0;
				d.sub = std::to_string(q.members.size()) + T(" Mitglieder", " members") + kDot + (along ? state : T("gespeichert", "saved"));
				for (const auto& [id, name] : q.members) {
					Detail::Tile t;
					t.name = name;
					t.initials = Initials(name);
					t.avatar = Avatar(name, aw, ah);
					for (const auto& m : m_members)
						if (m.id == id) t.active = m.active, t.cond = m.cond;
					d.tiles.push_back(std::move(t));
				}
				d.hint = q.members.empty() ? T("Mitglieder im Menü eines Begleiters zuordnen: Trupp ‹ › wählen.",
				                               "Assign members in a companion's menu: pick the squad with ‹ ›.")
				       : along            ? T("Enter: Befehle nur für diesen Trupp.", "Enter: orders for this squad only.")
				                          : T("Aktivieren heuert alle an und ruft sie herbei.", "Activate hires everyone and brings them over.");
				if (m_menu && m_squadMenu) {
					s.menu.open = true;
					s.menu.title = T("Trupp ", "Squad ") + q.name;
					for (const auto& it : SquadMenuItems(m_squadSel)) s.menu.items.push_back({ it.label, it.enabled, it.danger, it.good, it.glyph });
					s.menu.sel = std::clamp(m_menuSel, 0, std::max(0, int(s.menu.items.size()) - 1));
				}
			} else if (const Member* m = Selected()) {
				Detail& d = s.detail;
				d.show = true;
				d.phase = m_anim / 2;
				d.seed = m->id;
				d.robot = m_config.IsRobot(m->name);
				d.name = m->name;
				d.initials = Initials(m->name);
				d.avatar = Avatar(m->name, aw, ah);
				d.cond = m->cond;
				d.active = m->active;
				d.combat = m->combat;
				d.health = m->health;
				d.chip = chipOf(*m);
				const int         sq = SquadOf(m->id);
				const std::string group = (m->temporary ? T("Quest-Begleiter", "Quest follower") : m->group == Group::kConstellation ? "Constellation" : "Crew") +
				                          (sq >= 0 ? kDot + T("Trupp ", "Squad ") + m_squads[std::size_t(sq)].name : std::string());
				if (m->active) {
					d.sub = group + (m->id == m_main ? kDot + T("Hauptbegleiter", "Main companion") : std::string());
					d.condLabel = T("Zustand", "Condition");
					d.rows.push_back({ T("Befehl", "Order"), m->holding ? T("Hält Position", "Holding position") : T("Folgt dir", "Following you") });
					if (m->distance >= 0) d.rows.push_back({ T("Entfernung", "Distance"), Meters(m->distance) });
					else d.rows.push_back({ T("Ort", "Place"), m->where.empty() ? T("Nicht in der Nähe", "Not nearby") : m->where });
					if (m->combat) d.hotRow = int(d.rows.size());
					d.rows.push_back({ "Status", m->combat ? T("Im Kampf", "In combat") : T("In Bereitschaft", "Standing by") });
				} else {
					// the same rows as for the squad, so the panel looks the same
					d.sub = group;
					d.condLabel = T("Zustand", "Condition");
					d.rows.push_back({ T("Befehl", "Order"), T("Keiner", "None") });
					d.rows.push_back({ T("Ort", "Place"), m->where.empty() ? T("Unbekannt", "Unknown") : m->where });
					d.rows.push_back({ "Status", m->locked ? T("Für eine Mission festgelegt", "Locked in for a mission") : T("Verfügbar", "Available") });
				}
				if (m_menu && !m_squadMenu) {
					s.menu.open = true;
					s.menu.title = m->name;
					for (const auto& it : MemberItems(*m)) s.menu.items.push_back({ it.label, it.enabled, it.danger, it.good, it.glyph });
					s.menu.sel = std::clamp(m_menuSel, 0, std::max(0, int(s.menu.items.size()) - 1));
				}
			}

			const bool assignLine = m_menu && !m_squadMenu && s.menu.sel >= 0 && s.menu.sel < int(s.menu.items.size()) && Selected() &&
			                        MemberItems(*Selected())[std::size_t(s.menu.sel)].act == kActAssign;
			if (assignLine) s.prompts = { { kArrowsUD, T("Befehl", "Order") }, { kArrowsLR, T("Trupp", "Squad") }, { back, T("Schließen", "Close") } };
			else if (m_menu) s.prompts = { { kArrowsUD, T("Befehl", "Order") }, { "Enter", T("Ausführen", "Run") }, { back, T("Schließen", "Close") } };
			else if (m_button >= 0)
				s.prompts = { { kArrowsLR, T("Wählen", "Select") }, { "\xE2\x86\x93", T("Liste", "List") }, { "Enter", T("Ausführen", "Run") },
					{ back, T("Zurück", "Back") } };
			else
				s.prompts = { { kArrowsLR, T("Seite", "Page") }, { kArrowsUD, T("Wählen", "Select") },
					{ "Enter", m_tab == kTabSquads ? T("Optionen", "Options") : T("Befehle", "Orders") }, { back, T("Zurück", "Back") } };
			if (m_typing) {
				s.typing = true;
				s.typingTitle = T("Name des Trupps", "The squad's name");
				s.typingText = m_typed;
				s.caret = (m_anim / 10) % 2 == 0;
				s.typingHint = T("Tippe auf der Tastatur", "Type on the keyboard");
				s.prompts = { { "Enter", T("Übernehmen", "Save") }, { "Esc", T("Abbrechen", "Cancel") } };
			}
			// the heart monitor moves with the clock, read when the picture is drawn: even steps however late it is
			Host* host = &m_host;
			if (m_animStart < 0) m_animStart = m_host.Seconds();
			const double start = m_animStart;
			draw = [s = std::move(s), w, h, host, start]() mutable {
				const double now = host->Seconds();
				if (now > 0) s.detail.time = float(std::fmod(now - start, 3600.0));
				return DrawSquad(s, w, h);
			};
		}

		// drawn on the worker; a newer scene replaces one that has not started yet
		{
			std::lock_guard lk(m_drawLock);
			m_nextDraw = std::move(draw);
			if (m_drawQueued) return;
			m_drawQueued = true;
		}
		m_host.Post([this]() -> std::function<void()> {
			while (true) {
				std::function<Image()> f;
				{
					std::lock_guard lk(m_drawLock);
					f = std::move(m_nextDraw);
					m_nextDraw = nullptr;
					if (!f) {
						m_drawQueued = false;
						return nullptr;
					}
				}
				const Image img = f();
				m_host.SetImage("screen", &img);
			}
		});
	}
}
