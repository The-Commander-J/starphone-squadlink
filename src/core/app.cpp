#include "core/app.h"

#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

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
	}

	std::string Settings::Save() const
	{
		nlohmann::json j = { { "language", language }, { "widget", widget }, { "notifyDown", notifyDown } };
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
		nlohmann::json j = { { "v", 2 }, { "known", known }, { "holding", holding }, { "main", m_main ? Hex8(m_main) : std::string() } };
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

		std::set<uint32_t> inSquad;
		for (const auto& l : live) {
			if (!l.teammate || l.name.empty()) continue;
			Learn(l.id, l.name);
			Member m = make(l.id);
			m.active = true;
			active.push_back(std::move(m));
			inSquad.insert(l.id);
		}
		// members told to hold position stay in the squad (the game may drop their teammate flag while they wait),
		// until the game says they follow again (or were dismissed some other way)
		bool pruned = false;
		for (auto it = m_holding.begin(); it != m_holding.end();) {
			const auto li = byId.find(*it);
			if (li != byId.end() && li->second->waiting == 0 && !li->second->teammate) it = m_holding.erase(it), pruned = true;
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
		std::set<uint32_t> seenAvail;
		auto addAvail = [&](uint32_t id) {
			if (inSquad.count(id) || !seenAvail.insert(id).second) return;
			Member m = make(id);
			if (m.name.empty() || m.dead) return;
			avail.push_back(std::move(m));
		};
		for (const auto& [id, name] : m_known) addAvail(id);
		for (const auto& r : m_roster) addAvail(r.id);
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

	std::vector<int> App::TabRows() const
	{
		std::vector<int> rows;
		const Group      g = m_tab == 0 ? Group::kConstellation : Group::kCrew;
		bool             headA = false, headB = false;
		for (int i = 0; i < int(m_members.size()); ++i) {
			const Member& m = m_members[std::size_t(i)];
			if (m.group != g) continue;
			if (m.active && !headA) rows.push_back(-1), headA = true;
			if (!m.active && !headB) rows.push_back(-2), headB = true;
			rows.push_back(i);
		}
		return rows;
	}

	const Member* App::Selected() const
	{
		for (const auto& m : m_members)
			if (m.id == m_selId) return &m;
		return nullptr;
	}

	void App::FixSelection()
	{
		const auto rows = TabRows();
		const Group g = m_tab == 0 ? Group::kConstellation : Group::kCrew;
		if (const Member* m = Selected(); m && m->group == g) return;
		m_selId = 0;
		for (const int r : rows)
			if (r >= 0) {
				m_selId = m_members[std::size_t(r)].id;
				break;
			}
		if (!m_selId) m_menu = false;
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
		case Cmd::kDismiss: return a_squad ? T("Alle entlassen", "Dismiss all") : T("- Entlassen", "- Dismiss");
		case Cmd::kHire: return T("+ Trupp", "+ Squad");
		case Cmd::kAffinity: return T("Affinität +", "Affinity +");
		default: return "";
		}
	}

	std::vector<App::Item> App::SquadItems() const
	{
		std::vector<Item> v;
		// only the commands set up in the ini
		for (const Cmd c : { Cmd::kFollow, Cmd::kHold, Cmd::kRally, Cmd::kAffinity, Cmd::kDismiss })
			if (m_config.HasSquad(c)) v.push_back({ c, CmdLabel(c, true), true, c == Cmd::kDismiss });
		return v;
	}

	std::vector<App::Item> App::MemberItems(const Member& m) const
	{
		// only the commands set up in the ini
		std::vector<Item> v;
		const bool        con = m.group == Group::kConstellation;
		auto              add = [&](Cmd c, bool a_enabled = true, bool a_danger = false) {
            if (m_config.Has(c)) v.push_back({ c, CmdLabel(c, false), a_enabled, a_danger, c == Cmd::kHire });
		};
		if (m.active) {
			// both, the current state's opposite first (the game's follower state can lag behind)
			add(m.holding ? Cmd::kFollow : Cmd::kHold);
			add(m.holding ? Cmd::kHold : Cmd::kFollow);
			add(Cmd::kRally);
			add(Cmd::kInventory);
			if (con && m.id != m_main) add(Cmd::kMain);
			add(Cmd::kDismiss, true, true);
		} else {
			add(Cmd::kHire, !m.locked);
			add(Cmd::kRally, !m.locked);
			if (con && m.id != m_main) add(Cmd::kMain, !m.locked);
		}
		return v;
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
			if (m.active) ids.push_back(m.id), who.push_back({ m.id, m.name });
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
			m_host.SetTimer("anim", 100, true);  // the heart monitor and running names
			Show();
			return 0;
		case kClose:
			m_shown = false;
			m_menu = false;
			m_host.SetTimer("tick", 0, false);
			m_host.SetTimer("anim", 0, false);
			return 0;
		case kKeyEvent:
			switch (m_view) {
			case View::kSquad: return SquadKey(ev.key);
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
		m_charLoaded = false;
		m_members.clear();
		m_crew.clear();
		m_roster.clear();
		m_down.clear();
		m_menu = false;
		m_selId = 0;
	}

	int App::SquadKey(int a_key)
	{
		const Member* sel = Selected();
		if (m_menu && sel) {
			const auto items = MemberItems(*sel);
			if (items.empty()) {
				m_menu = false;
				Redraw();
				return 1;
			}
			switch (a_key) {
			case kUp: m_menuSel = (m_menuSel + int(items.size()) - 1) % int(items.size()); break;
			case kDown: m_menuSel = (m_menuSel + 1) % int(items.size()); break;
			case kEnter: {
				const Item& it = items[std::size_t(std::clamp(m_menuSel, 0, int(items.size()) - 1))];
				if (!it.enabled) {
					m_host.Sound("back");  // locked in for a mission
					return 1;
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
		m_menu = false;

		const auto rows = TabRows();
		std::vector<int> members;  // row positions of members
		int              cur = -1;
		for (int i = 0; i < int(rows.size()); ++i)
			if (rows[std::size_t(i)] >= 0) {
				if (m_members[std::size_t(rows[std::size_t(i)])].id == m_selId) cur = int(members.size());
				members.push_back(rows[std::size_t(i)]);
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
				if (members.empty()) return 1;
				m_button = -1;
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
					for (const auto& m : m_members) n += m.active ? 1 : 0;
					if (!n) return 1;
					m_host.Dialog("dismiss_all", T("Alle entlassen?", "Dismiss everyone?"),
						std::to_string(n) + T(" Mitglieder verlassen den Trupp.", " members leave the squad."), T("Entlassen", "Dismiss"),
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
			else m_selId = m_members[std::size_t(members[std::size_t(cur - 1)])].id;
			break;
		case kDown:
			if (cur + 1 < int(members.size())) m_selId = m_members[std::size_t(members[std::size_t(cur + 1)])].id;
			else return 1;
			break;
		case kLeft:
		case kRight:
			m_tab = 1 - m_tab;
			m_selId = 0;
			FixSelection();
			break;
		case kEnter:
			if (!sel || MemberItems(*sel).empty()) return 1;
			m_menu = true;
			m_menuSel = 0;
			break;
		default: return 0;  // Back: leave the app
		}
		m_host.Sound("move");
		Redraw();
		return 1;
	}

	bool App::FixRow() const { return m_charLoaded && m_config.Has(Cmd::kFix); }

	int App::SettingsKey(int a_key)
	{
		const int rows = FixRow() ? 4 : 3;
		if (m_settingsSel >= rows) m_settingsSel = 0;
		switch (a_key) {
		case kUp: m_settingsSel = (m_settingsSel + rows - 1) % rows; m_fixDone = false; break;
		case kDown: m_settingsSel = (m_settingsSel + 1) % rows; m_fixDone = false; break;
		case kLeft:
		case kRight:
		case kEnter: {
			if (m_settingsSel == 3) {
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
			else m_settings.notifyDown = !m_settings.notifyDown;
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
				{ T("Push-Benachrichtigung bei Kampfunfähigkeit", "Push notification when someone is down"), m_settings.notifyDown ? T("An", "On") : T("Aus", "Off") } };
			s.hints = { T("Sprache der App.", "The app's language."),
				T("Solange jemand im Trupp kritisch oder kampfunfähig ist, zeigt der Startbildschirm des Handys eine Warnzeile, z. B. „Sam Coe kritisch“. Auch wenn Squad Link nicht offen ist.",
					"While someone in the squad is critical or down, the phone's home screen shows a warning line, e.g. \"Sam Coe critical\". Even when Squad Link is closed."),
				T("Einmalige Benachrichtigung des Handys, sobald jemand im Trupp kampfunfähig wird.",
					"A one-time phone notification as soon as someone in the squad goes down."),
				T("Die Reparatur aus dem TGAH-Terminal für alle im Trupp: hilft, wenn jemand hängen bleibt oder trotz Befehl nicht mehr folgt.",
					"The TGAH terminal's repair for everyone in the squad: helps when someone gets stuck or stops following.") };
			if (FixRow()) {
				const bool any = std::any_of(m_members.begin(), m_members.end(), [](const Member& m) { return m.active; });
				s.actionRow = int(s.rows.size());
				s.rows.push_back({ T("Folgen reparieren (ganzer Trupp)", "Fix following (whole squad)"),
					!any ? T("Niemand im Trupp", "Nobody in the squad") : m_fixDone ? T("Erledigt", "Done") : T("Ausführen", "Run") });
			}
			s.sel = m_settingsSel;
			s.note = T("Befehle von „The Gang's All Here“: Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini", "Commands of The Gang's All Here: Data\\SFSE\\Plugins\\StarPhoneSquadLink.ini") +
			         std::string("  \xC2\xB7  v") + kVersion;
			s.prompts = { { kArrowsUD, T("Wählen", "Select") }, { kArrowsLR, T("Ändern", "Change") }, { back, T("Zurück", "Back") } };
			if (s.sel == s.actionRow) s.prompts[1] = { "Enter", T("Ausführen", "Run") };
			draw = [s, w, h]() { return DrawSettings(s, w, h); };
		} else {
			SquadScene s;
			s.header = "SquadLink";
			int active = 0, holding = 0, con[2] = { 0, 0 }, conAll[2] = { 0, 0 };
			// the squad's members only: the game's combat flag of the player stays set after a fight (first test)
			bool anyCombat = false;
			for (const auto& m : m_members) {
				const int g = m.group == Group::kConstellation ? 0 : 1;
				++conAll[g];
				if (m.active) {
					++active, ++con[g];
					holding += m.holding ? 1 : 0;
					anyCombat = anyCombat || m.combat;
				}
			}
			s.right = std::to_string(active) + T(" im Trupp", " in squad");
			if (holding) s.right += kDot + std::to_string(holding) + T(" hält Position", " holding");
			s.combat = anyCombat;
			s.combatLabel = T("IM KAMPF", "IN COMBAT");
			s.idleLabel = "STAND-BY";
			s.settingsLabel = T("Einstellungen", "Settings");  // a gear icon when the icon font has one
			s.squadLabel = T("GANZER TRUPP", "WHOLE SQUAD");
			for (const auto& it : SquadItems()) s.buttons.push_back({ it.label, it.enabled && active > 0, it.danger });
			s.button = m_button;
			s.settingsSel = m_button >= 0 && m_button == int(SquadItems().size());
			s.tabs = { "Constellation (" + std::to_string(con[0]) + "/" + std::to_string(conAll[0]) + ")",
				"Crew (" + std::to_string(con[1]) + "/" + std::to_string(conAll[1]) + ")" };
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
					sub = m.holding ? T("Hält Position", "Holding position") : T("Folgt", "Following");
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

			const auto rows = TabRows();
			int        nActive = 0, nAvail = 0;
			for (const int r : rows)
				if (r >= 0) (m_members[std::size_t(r)].active ? nActive : nAvail)++;
			for (const int r : rows) {
				Row row;
				if (r < 0) {
					row.heading = true;
					row.name = r == -1 ? T("IM TRUPP", "IN SQUAD") : T("VERFÜGBAR", "AVAILABLE");
					row.count = std::to_string(r == -1 ? nActive : nAvail);
				} else {
					const Member& m = m_members[std::size_t(r)];
					row.name = m.name;
					row.sub = subOf(m);
					row.cond = m.cond;
					row.active = m.active;
					row.locked = m.locked;
					row.combat = m.active && m.combat;
					row.chip = chipOf(m);
					if (m.id == m_selId && m_button < 0) s.sel = int(s.rows.size());
				}
				s.rows.push_back(std::move(row));
			}
			s.empty = m_tab == 0 ? T("Noch kein Constellation-Mitglied getroffen.", "No Constellation member met yet.")
			                     : T("Noch keine Crew angeheuert.", "No crew hired yet.");

			if (const Member* m = Selected()) {
				Detail& d = s.detail;
				d.show = true;
				d.phase = m_anim;
				d.seed = m->id;
				d.robot = m_config.IsRobot(m->name);
				d.name = m->name;
				d.initials = Initials(m->name);
				int aw = 0, ah = 0;
				AvatarSize(w, h, aw, ah);
				d.avatar = Avatar(m->name, aw, ah);
				d.cond = m->cond;
				d.active = m->active;
				d.combat = m->combat;
				d.health = m->health;
				d.chip = chipOf(*m);
				const std::string group = m->group == Group::kConstellation ? "Constellation" : "Crew";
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
				for (const auto& it : MemberItems(*m)) d.actions.push_back({ it.label, it.enabled, it.danger, it.good });
				if (m_menu) {
					s.menu.open = true;
					s.menu.title = m->name;
					for (const auto& it : MemberItems(*m)) {
						const Glyph g = it.cmd == Cmd::kFollow ? Glyph::kFollow : it.cmd == Cmd::kHold ? Glyph::kHold :
						                it.cmd == Cmd::kRally ? Glyph::kSummon : it.cmd == Cmd::kInventory ? Glyph::kInventory : Glyph::kNone;
						s.menu.items.push_back({ it.label, it.enabled, it.danger, it.good, g });
					}
					s.menu.sel = std::clamp(m_menuSel, 0, int(s.menu.items.size()) - 1);
				}
			}

			if (m_menu) s.prompts = { { kArrowsUD, T("Befehl", "Order") }, { "Enter", T("Ausführen", "Run") }, { back, T("Schließen", "Close") } };
			else if (m_button >= 0)
				s.prompts = { { kArrowsLR, T("Wählen", "Select") }, { "\xE2\x86\x93", T("Liste", "List") }, { "Enter", T("Ausführen", "Run") },
					{ back, T("Zurück", "Back") } };
			else
				s.prompts = { { kArrowsLR, T("Gruppe", "Group") }, { kArrowsUD, T("Wählen", "Select") }, { "Enter", T("Befehle", "Orders") },
					{ back, T("Zurück", "Back") } };
			draw = [s = std::move(s), w, h]() { return DrawSquad(s, w, h); };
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
