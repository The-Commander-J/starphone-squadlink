// Tests for the Squad Link core: the settings file, conditions and the app driven through a fake phone and game.
//
//   SquadTest <scratch folder> [font file]
//
// Pictures of every view are written to the scratch folder (squad_*.png). Exit code 0 = all passed.

#include "core/app.h"
#include "core/util.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if __has_include(<stb_image_write.h>)
#	include <stb_image_write.h>
#else
#	include <stb/stb_image_write.h>
#endif

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

using namespace Squad;

namespace
{
	int g_failed = 0, g_checks = 0;

#define CHECK(cond)                                                       \
	do {                                                                  \
		++g_checks;                                                       \
		if (!(cond)) {                                                    \
			++g_failed;                                                   \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                 \
	} while (0)

	std::filesystem::path g_scratch;

	struct FakeHost : Host
	{
		std::string                        page, widget, dialogTag, dialogText, lastSound, lastFetch, notified, keyboardTag, keyboardText;
		std::map<std::string, std::string> store[2];
		bool                               character = true, german = true;
		std::map<uint32_t, Squad::Live>    world;  // every actor the game knows
		bool                               combat = false;
		std::vector<std::string>           console;
		std::map<std::string, uint32_t>    timers;
		int                                w = 636, h = 566;  // the first test phone (log of the first test)
		Image                              screen;
		std::string                        dir;

		void SetPage(const std::string& a_json) override { page = a_json; }
		void SetImage(const std::string& a_name, const Image* a_image) override
		{
			if (a_name == "screen" && a_image) screen = *a_image;
		}
		bool StoreGet(int s, const std::string& k, std::string& v) override
		{
			if (s == kCharacter && !character) return false;
			const auto it = store[s].find(k);
			if (it == store[s].end()) return false;
			v = it->second;
			return true;
		}
		bool StoreSet(int s, const std::string& k, const std::string* v) override
		{
			if (s == kCharacter && !character) return false;
			if (v) store[s][k] = *v;
			else store[s].erase(k);
			return true;
		}
		void Fetch(const std::string& k, const std::string&) override { lastFetch = k; }
		bool Live(const std::vector<uint32_t>& ids, const std::string&, bool& a_combat, std::vector<Squad::Live>& out) override
		{
			if (!character) return false;
			a_combat = combat;
			out.clear();
			for (const auto& [id, l] : world)
				if (l.teammate || std::find(ids.begin(), ids.end(), id) != ids.end()) out.push_back(l);
			return true;
		}
		std::vector<CrewInfo> roster;  // hired / recruited anywhere
		void Roster(std::vector<CrewInfo>& out) override { out = roster; }
		int         probes = 0;
		std::string Probe() override { ++probes; return "412 umgebung-20261227-101500.csv"; }
		void Console(const std::string& l) override { console.push_back(l); }
		std::map<std::string, uint32_t> forms = { { "TGAH_TerminalSystemQuest", 0x0A000884 }, { "TGAH_Companions", 0x0A000883 } };
		bool FormId(const std::string& e, uint32_t& id) override
		{
			const auto it = forms.find(e);
			id = it == forms.end() ? 0 : it->second;
			return id != 0;
		}
		void SetTimer(const std::string& t, uint32_t ms, bool) override { timers[t] = ms; }
		void SetWidget(const std::string& t) override { widget = t; }
		void Notify(const std::string&, const std::string& t) override { notified = t; }
		void Dialog(const std::string& tag, const std::string&, const std::string& text, const std::string&, const std::string&) override
		{
			dialogTag = tag;
			dialogText = text;
		}
		void Keyboard(const std::string& tag, const std::string&, const std::string& text, int) override { keyboardTag = tag, keyboardText = text; }
		bool               captured = false;
		uint32_t           pad = kPadA;  // a controller: the phone's keyboard (automatic)
		std::vector<Typed> typed;
		bool               Capture(bool on) override { return captured = on, true; }
		std::vector<Typed> TakeTyped() override { auto t = std::move(typed); typed.clear(); return t; }
		uint32_t           PadButtons() override { return pad; }
		void Sound(const std::string& s) override { lastSound = s; }
		bool PreferGerman() override { return german; }
		void Post(Job j) override
		{
			if (auto then = j()) then();
		}
		void Log(const std::string& t) override { std::printf("  log: %s\n", t.c_str()); }
		void CanvasSize(int& a_w, int& a_h) override { a_w = w, a_h = h; }
		std::string DataDir() override { return dir; }

		void Add(uint32_t id, const char* name, bool teammate, float health, bool combatNow = false, float dist = -1, bool down = false, bool locked = false)
		{
			Squad::Live l;
			l.id = id;
			l.name = name;
			l.teammate = teammate;
			l.loaded = dist >= 0;
			l.health = health;
			l.combat = combatNow;
			l.distance = dist;
			l.down = down;
			l.locked = locked;
			world[id] = l;
		}
	};

	int  Key(App& a, int k) { return a.OnEvent({ kKeyEvent, "", k, 0, "" }); }
	void Tick(App& a) { a.OnEvent({ kTimer, "tick", 0, 0, "" }); }
	void Open(App& a, const std::string& target = "") { a.OnEvent({ kOpen, target, 0, 0, "" }); }
	void Crew(App& a, const std::string& json) { a.OnEvent({ kFetch, "crew", 0, 1, json }); }
	void Dialog(App& a, const std::string& tag, int v) { a.OnEvent({ kDialog, tag, 0, v, "" }); }

	void Save(const FakeHost& h, const char* a_name)
	{
		const auto path = Utf8(g_scratch / a_name);
		stbi_write_png(path.c_str(), h.screen.w, h.screen.h, 4, h.screen.rgba.data(), h.screen.w * 4);
	}

	const Member* Find(const App& a, const char* name)
	{
		for (const auto& m : a.Members())
			if (m.name == name) return &m;
		return nullptr;
	}

	void TestConfig()
	{
		CHECK(ConditionOf(0.9f, false, false) == Condition::kNominal);
		CHECK(ConditionOf(0.6f, false, false) == Condition::kCaution);
		CHECK(ConditionOf(0.3f, false, false) == Condition::kCaution);
		CHECK(ConditionOf(0.29f, false, false) == Condition::kCritical);
		CHECK(ConditionOf(0.5f, true, false) == Condition::kDown);
		CHECK(ConditionOf(0.0f, false, false) == Condition::kDown);
		CHECK(ConditionOf(-1, false, false) == Condition::kUnknown);

		Config c = Config::Defaults();
		CHECK(c.IsConstellation("sarah morgan") && c.IsConstellation("Andreja") && c.IsConstellation("Vasco") && !c.IsConstellation("Heller"));
		CHECK(c.Lines(Cmd::kRally, { 0x5986, "Sarah Morgan" }) == std::vector<std::string>{ "00005986.moveto player" });
		// the functions of The Gang's All Here when its quests exist, else the game's follower system
		const auto tgah = [](const std::string& e, uint32_t& id) { id = e == "TGAH_TerminalSystemQuest" ? 0x0A000884 : e == "TGAH_Companions" ? 0x0A000883 : 0; return id != 0; };
		const auto none = [](const std::string&, uint32_t& id) { id = 0; return false; };
		const auto hold = c.Lines(Cmd::kHold, { 0x5986, "Sarah Morgan" });
		CHECK(hold.size() == 1);
		CHECK(Config::Resolve(hold[0], tgah) == "cqf 0A000884 \"Aurie:TGAH:Quest:TerminalSystemQuestScript.WaitFollower\" 00005986");
		CHECK(Config::Resolve(hold[0], none) == "cqf SQ_Followers \"SQ_FollowersScript.CommandWait\" 00005986");
		const auto main = c.Lines(Cmd::kMain, { 0x5987, "Sam Coe" });
		CHECK(Config::Resolve(main[0], tgah) == "cqf 0A000883 \"Aurie:TGAH:Quest:CompanionsScript.SetMainCompanion\" 00005987");
		CHECK(Config::Resolve(main[0], none) == "cgf \"Aurie:TGAH:Util.SetMCSam\"");
		CHECK(Config::Resolve(c.Lines(Cmd::kDismiss, { 0x5987, "Sam Coe" })[0], none).empty());
		// squad commands run the member command for each (the game's "all followers" functions miss Vasco)
		CHECK(c.SquadLines(Cmd::kHold, { { 1, "A" }, { 2, "B" } }).size() == 2);
		CHECK(Config::Resolve(c.SquadLines(Cmd::kHold, { { 1, "A" }, { 2, "B" } })[1], none) == "cqf SQ_Followers \"SQ_FollowersScript.CommandWait\" 00000002");
		CHECK(c.SquadLines(Cmd::kRally, { { 1, "A" }, { 2, "B" } }) == (std::vector<std::string>{ "00000001.moveto player", "00000002.moveto player" }));
		CHECK(c.Has(Cmd::kDismiss) && c.HasSquad(Cmd::kDismiss) && c.Has(Cmd::kHire) && c.Has(Cmd::kFix) && !c.HasSquad(Cmd::kAffinity));

		c.Parse("[constellation]\nnames = Sarah Morgan; Vasco\n[commands]\nhold = cqf TGAH \"TGAH:Main.Wait\" {id} | {id}.evp\nhold_all = cqf TGAH \"TGAH:Main.WaitAll\"\ndismiss_all = say {name}\n");
		CHECK(c.IsConstellation("VASCO") && !c.IsConstellation("Andreja"));
		CHECK(c.Lines(Cmd::kHold, { 0xAB, "X" }) == (std::vector<std::string>{ "cqf TGAH \"TGAH:Main.Wait\" 000000AB", "000000AB.evp" }));
		CHECK(c.SquadLines(Cmd::kHold, { { 1, "A" }, { 2, "B" } }) == std::vector<std::string>{ "cqf TGAH \"TGAH:Main.WaitAll\"" });
		CHECK(c.SquadLines(Cmd::kDismiss, { { 1, "A" }, { 2, "B" } }) == (std::vector<std::string>{ "say A", "say B" }));

		const auto crew = ParseCrew(R"([{"id":"0000ABCD","name":"Vasco","where":"Frontier","dead":false,"distance":14.5},{"id":"x","name":""}])");
		CHECK(crew.size() == 1 && crew[0].id == 0xABCD && crew[0].where == "Frontier" && crew[0].distance > 14);
		CHECK(ParseCrew("kaputt").empty());
	}

	void WriteAvatar(const std::string& a_dir)
	{
		// a 64 x 80 test picture: a face-like gradient, transparent corners
		const int            w = 64, h = 80;
		std::vector<uint8_t> px(std::size_t(w * h * 4));
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				uint8_t* p = &px[std::size_t((y * w + x) * 4)];
				const float dx = float(x - w / 2) / float(w / 2), dy = float(y - h / 2) / float(h / 2);
				const bool  in = dx * dx + dy * dy * 0.8f < 0.8f;
				p[0] = uint8_t(120 + y), p[1] = uint8_t(80 + x), p[2] = 60, p[3] = in ? 255 : 0;
			}
		const auto folder = std::filesystem::path(a_dir) / "StarPhoneSquadLink" / "avatars";
		std::filesystem::create_directories(folder);
		stbi_write_png(Utf8(folder / "sarah.png").c_str(), w, h, 4, px.data(), w * 4);
	}

	// nobody along (in space, everyone dismissed): down from the commands still reaches the pages
	void TestEmpty()
	{
		FakeHost host;
		host.dir = Utf8(g_scratch / "data_empty");
		std::filesystem::remove_all(host.dir);
		std::filesystem::create_directories(host.dir);
		App app(host);
		app.Start();
		host.Add(0x6003, "Rafael Aguerro", false, 1.0f);
		host.roster = { { 0x6003, "Rafael Aguerro", "Außenposten Jemison", false, -1 } };
		Open(app);
		CHECK(app.Tab() == 0);
		Key(app, kUp);  // up to the commands
		Key(app, kRight);
		Key(app, kDown);  // back to the (empty) list
		Key(app, kRight);  // the next page
		CHECK(app.Tab() == 1);
		Key(app, kRight);
		CHECK(app.Tab() == 2 && app.SelectedId() == 0x6003);  // Verfügbar: Rafael, ready to activate
		app.OnEvent({ kClose, "", 0, 0, "" });
	}

	void TestApp()
	{
		FakeHost host;
		host.dir = Utf8(g_scratch / "data");
		std::filesystem::remove_all(host.dir);
		std::filesystem::create_directories(host.dir);
		WriteAvatar(host.dir);
		// a file from 0.1.0 (no version, empty commands) is replaced, the old one kept
		WriteFile(std::filesystem::path(host.dir) / kIniName, "[commands]\nrally = {id}.moveto player\nhold =\n");
		host.store[kGlobal]["settings"] = R"({"language":1})";  // German (English is the default)
		App app(host);
		app.Start();
		CHECK(std::filesystem::exists(std::filesystem::path(host.dir) / (std::string(kIniName) + ".bak")));
		CHECK(app.CurrentConfig().Has(Cmd::kHold) && app.CurrentConfig().version == kConfigVersion);
		CHECK(host.timers["watch"] == 3000);

		// no character: a message
		host.character = false;
		Open(app);
		CHECK(app.CurrentView() == App::View::kNoCharacter);
		Save(host, "squad_0_no_character.png");
		app.OnEvent({ kClose, "", 0, 0, "" });
		host.character = true;

		// the squad: three companions following, one met before (Barrett), crew from the phone
		host.Add(0x5986, "Sarah Morgan", true, 0.9f, false, 6);
		host.Add(0x5987, "Sam Coe", true, 0.45f, false, 11);
		host.Add(0x59A9, "Andreja", true, 0.95f, false, 40);
		host.Add(0x6001, "Barrett", false, 1.0f);
		host.Add(0x6002, "Matteo Khatri", false, 1.0f, false, -1, false, true);
		host.Add(0x7001, "Vasco", true, 0.2f, false, 14);
		host.Add(0x7002, "Marika Boros", true, 0.0f, false, 22, true);
		host.Add(0x7003, "Never Met", false, 1.0f);  // not in the crew, never a teammate: not shown
		host.world[0x7002].crew = true;  // Marika: hired crew (the game's crew faction)
		host.store[kCharacter]["squad"] = R"({"v":2,"known":{"00006001":"Barrett","00006002":"Matteo Khatri"}})";
		// Rafael: recruited, at an outpost, never in the squad since Squad Link came
		host.Add(0x6003, "Rafael Aguerro", false, 1.0f);
		host.roster = { { 0x6003, "Rafael Aguerro", "Außenposten Jemison", false, -1 },
			{ 0x6004, "Lyria Vantablack of the Long Name", "Außenposten Jemison", false, -1 } };
		host.Add(0x6004, "Lyria Vantablack of the Long Name", false, 1.0f);
		Open(app);
		CHECK(host.page.find("mem:screen") != std::string::npos);
		CHECK(host.lastFetch == "crew" && host.timers["tick"] == 1000);
		Crew(app, R"([{"id":"00007001","name":"Vasco","where":"Frontier","dead":false},{"id":"00007004","name":"Heller","where":"Outpost Jemison II","dead":false}])");
		CHECK(Find(app, "Sarah Morgan") && Find(app, "Sarah Morgan")->active && Find(app, "Sarah Morgan")->group == Group::kConstellation);
		CHECK(Find(app, "Sam Coe")->cond == Condition::kCaution);
		CHECK(Find(app, "Barrett") && !Find(app, "Barrett")->active);
		CHECK(Find(app, "Matteo Khatri") && Find(app, "Matteo Khatri")->locked);
		CHECK(Find(app, "Heller") && !Find(app, "Heller")->active && Find(app, "Heller")->group == Group::kCrew);
		CHECK(!Find(app, "Never Met"));
		CHECK(Find(app, "Rafael Aguerro") && !Find(app, "Rafael Aguerro")->active && Find(app, "Rafael Aguerro")->where == "Außenposten Jemison");
		CHECK(Find(app, "Marika Boros")->cond == Condition::kDown);
		CHECK(host.notified.find("Marika") != std::string::npos);
		CHECK(host.widget == "Marika Boros kampfunfähig");
		CHECK(app.Tab() == 0 && app.SelectedId() == 0x59A9);  // everyone along by name: Andreja first
		Save(host, "squad_1_overview_de.png");
		for (int i = 0; i < 3; ++i) Key(app, kDown);  // Marika, Sam, Sarah Morgan: avatars\sarah.png
		CHECK(app.SelectedId() == 0x5986);
		Save(host, "squad_1b_avatar_de.png");
		Key(app, kDown);  // Vasco: a robot, the core monitor
		CHECK(app.SelectedId() == 0x7001);
		Save(host, "squad_1c_robot_de.png");
		for (int i = 0; i < 4; ++i) Key(app, kUp);

		// Sam Coe: hold position, rally, main companion from the member menu
		Key(app, kDown);
		Key(app, kDown);
		CHECK(app.SelectedId() == 0x5987);
		Key(app, kEnter);
		CHECK(app.MenuOpen());
		Save(host, "squad_2_menu_de.png");
		Key(app, kEnter);  // Position halten
		CHECK(host.console.size() == 1 && host.console.back() == "cqf 0A000884 \"Aurie:TGAH:Quest:TerminalSystemQuestScript.WaitFollower\" 00005987");
		CHECK(app.Holding().count(0x5987) == 1 && Find(app, "Sam Coe")->holding && !app.MenuOpen());
		Key(app, kEnter);
		Key(app, kDown);
		Key(app, kDown);  // Folgen, Position halten, Zu mir holen
		Key(app, kEnter);
		CHECK(host.console.back() == "00005987.moveto player");
		Key(app, kEnter);
		for (int i = 0; i < 5; ++i) Key(app, kDown);  // Folgen, Position halten, Herbeirufen, Inventar, Trupp, Als Hauptbegleiter
		Key(app, kEnter);
		CHECK(host.console.back() == "cqf 0A000883 \"Aurie:TGAH:Quest:CompanionsScript.SetMainCompanion\" 00005987" && app.MainId() == 0x5987);
		// the game's follower state wins over what Squad Link remembers
		host.world[0x5987].waiting = 0;
		Tick(app);
		CHECK(!Find(app, "Sam Coe")->holding);
		host.world[0x5987].waiting = 1;
		Tick(app);
		CHECK(Find(app, "Sam Coe")->holding);
		host.world[0x5987].waiting = -1;
		Tick(app);

		// the available page (right twice): Constellation first, Barrett
		Key(app, kRight);
		Key(app, kRight);
		CHECK(app.Tab() == App::kTabAvailable && app.SelectedId() == 0x6001);
		Save(host, "squad_5_available_de.png");
		Key(app, kLeft);
		Key(app, kLeft);
		CHECK(app.Tab() == App::kTabActive);

		// the squad buttons: up from the first row (Folgen, Position halten, Sammeln)
		for (int i = 0; i < 10; ++i) Key(app, kUp);
		CHECK(app.FocusButton() == 0);
		Key(app, kRight);
		Key(app, kRight);  // Sammeln
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 5);  // everyone in the squad
		Key(app, kRight);  // Alle entlassen: asks first
		Key(app, kEnter);
		CHECK(host.dialogTag == "dismiss_all");
		Dialog(app, "dismiss_all", 1);  // cancelled
		Key(app, kLeft);
		Key(app, kLeft);  // Position halten
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 5 && host.console[0].find("TerminalSystemQuestScript.WaitFollower") != std::string::npos);
		Key(app, kLeft);  // Folgen
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 15 && host.console.back().find(".evp") != std::string::npos);  // 3 lines each
		Key(app, kDown);
		CHECK(app.FocusButton() == -1);

		// squads: Sam (the main companion, first) into a new one from his menu, named on the keyboard
		CHECK(app.SelectedId() == 0x5987);
		Key(app, kEnter);
		for (int i = 0; i < 4; ++i) Key(app, kDown);  // Position halten, Folgen, Herbeirufen, Inventar, Trupp
		Key(app, kRight);                              // none -> a new one
		Save(host, "squad_12_assign_menu_de.png");
		Key(app, kEnter);
		CHECK(app.Squads().size() == 1 && app.SquadOf(0x5987) == 0 && host.keyboardTag == "rename:0" && host.keyboardText == "Alpha");
		app.OnEvent({ kText, "rename:0", 0, 1, "ALPHA TEAM" });
		CHECK(app.Squads()[0].name == "Alpha Team");
		// Sarah too: right on the squad line takes Alpha Team at once
		Key(app, kDown);  // Sam, Andreja (no squad), Marika, Sarah
		Key(app, kDown);
		Key(app, kDown);
		CHECK(app.SelectedId() == 0x5986);
		Key(app, kEnter);
		for (int i = 0; i < 4; ++i) Key(app, kDown);
		Key(app, kRight);
		CHECK(app.SquadOf(0x5986) == 0);
		Key(app, kBack);
		CHECK(!app.MenuOpen());
		Save(host, "squad_13_active_by_squad_de.png");
		// the squads page: Alpha Team is active; hold position for it alone
		Key(app, kRight);
		CHECK(app.Tab() == App::kTabSquads && app.SquadSel() == 0 && app.SquadActive(0));
		Save(host, "squad_14_squads_de.png");
		Key(app, kEnter);
		Key(app, kDown);  // Folgen, Position halten
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 2 && host.console[0].find("WaitFollower") != std::string::npos);
		Key(app, kEnter);
		Key(app, kUp);  // wraps: Deaktivieren
		Save(host, "squad_15_squad_menu_de.png");
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 2 && host.console[0].find("DismissFollower") != std::string::npos);
		// the game lets them go: Alpha Team is saved, activating hires and brings both
		host.world[0x5987].teammate = false;
		host.world[0x5986].teammate = false;
		Tick(app);
		CHECK(!app.SquadActive(0));
		Save(host, "squad_16_squad_saved_de.png");
		Key(app, kEnter);  // Aktivieren
		host.console.clear();
		Key(app, kEnter);
		CHECK(host.console.size() == 4 && host.console[0].find("TeleportFollower") != std::string::npos && host.console[1].find("moveto") != std::string::npos);
		host.world[0x5987].teammate = true;
		host.world[0x5986].teammate = true;
		Tick(app);
		CHECK(app.SquadActive(0));
		// a second, empty squad from "+ New squad" (everyone along is in one already? no: Andreja, Marika, Vasco)
		Key(app, kDown);
		Key(app, kEnter);
		CHECK(app.Squads().size() == 2 && app.SquadOf(0x59A9) == 1 && host.keyboardTag == "rename:1");
		app.OnEvent({ kText, "rename:1", 0, 0, "" });  // cancelled: keeps Bravo
		CHECK(app.Squads()[1].name == "Bravo");
		// the PC keyboard (automatic, no controller button held): typed in the app, every character
		host.pad = 0;
		Key(app, kEnter);  // Bravo's menu
		for (int i = 0; i < 3; ++i) Key(app, kDown);  // Folgen, Position halten, Herbeirufen, Umbenennen
		host.keyboardTag.clear();
		Key(app, kEnter);
		CHECK(app.Typing() && host.keyboardTag.empty() && host.captured);
		host.typed = { { Typed::kBackspace, "" }, { Typed::kChar, "\xC3\xB6" }, { Typed::kChar, "!" } };  // "Brav" + "ö!"
		app.OnEvent({ kTimer, "type", 0, 0, "" });
		Save(host, "squad_18_typing_de.png");
		host.typed = { { Typed::kEnter, "" } };
		app.OnEvent({ kTimer, "type", 0, 0, "" });
		CHECK(!app.Typing() && !host.captured && app.Squads()[1].name == "Brav\xC3\xB6!");
		Key(app, kLeft);
		CHECK(app.Tab() == App::kTabActive);

		// a quest follower (no companion, no crew): no dismissing, no squad, kept out of the squad's orders
		host.Add(0x8001, "Alden Clarke", true, 1.0f, false, 8);
		Tick(app);
		CHECK(Find(app, "Alden Clarke") && Find(app, "Alden Clarke")->temporary && !Find(app, "Marika Boros")->temporary);
		for (int i = 0; i < 10; ++i) Key(app, kDown);  // the last row: Alden under QUEST-BEGLEITER
		CHECK(app.SelectedId() == 0x8001);
		Key(app, kEnter);
		Save(host, "squad_17_quest_follower_de.png");
		Key(app, kBack);
		for (int i = 0; i < 12; ++i) Key(app, kUp);
		Key(app, kRight);  // Position halten for everyone
		host.console.clear();
		Key(app, kEnter);
		CHECK(!host.console.empty() && std::none_of(host.console.begin(), host.console.end(), [](const std::string& l) { return l.find("00008001") != std::string::npos; }));
		Key(app, kDown);
		host.world[0x8001].teammate = false;  // the quest ends
		Tick(app);
		CHECK(!Find(app, "Alden Clarke"));  // not offered as available

		// hired crew may share a name (generic specialists): both listed; not folded like copies of named people
		{
			const auto roster = host.roster;
			host.Add(0x9001, "Ballistic Weapons Specialist", false, 1.0f);
			host.Add(0x9002, "Ballistic Weapons Specialist", false, 1.0f);
			host.roster.push_back({ 0x9001, "Ballistic Weapons Specialist", "Frontier", false, -1 });
			host.roster.push_back({ 0x9002, "Ballistic Weapons Specialist", "Frontier", false, -1 });
			host.Add(0x9004, "Alden Clarke", false, 1.0f);  // copies of a named person: one at an outpost, one nowhere
			host.Add(0x9005, "Alden Clarke", false, 1.0f);
			host.world[0x9004].unique = host.world[0x9005].unique = true;
			host.roster.push_back({ 0x9005, "Alden Clarke", "", false, -1 });
			host.roster.push_back({ 0x9004, "Alden Clarke", "Außenposten Jemison", false, -1 });
			host.Add(0x9006, "Outpost Robot", false, 1.0f);  // not in TGAH's list (no crew keyword): not offered
			host.world[0x9006].listed = 0;
			host.roster.push_back({ 0x9006, "Outpost Robot", "Außenposten Jemison", false, -1 });
			host.Add(0x9007, "Stale Flag", true, 1.0f);  // the teammate flag far away, no active follower: not along
			host.world[0x9007].follower = 0;
			host.Add(0x9008, "Real Follower", false, 1.0f);  // an active follower (TGAH's check) without the teammate flag
			host.world[0x9008].follower = 1;
			host.roster.push_back({ 0x9008, "Real Follower", "", false, -1 });
			// someone the phone listed once whom the game no longer has: forgotten once the phone drops them
			Crew(app, R"([{"id":"00009009","name":"Ghost","where":"Frontier","dead":false}])");
			CHECK(Find(app, "Ghost"));
			Crew(app, R"([{"id":"00007001","name":"Vasco","where":"Frontier","dead":false},{"id":"00007004","name":"Heller","where":"Outpost Jemison II","dead":false}])");
			for (int i = 0; i < 10; ++i) Tick(app);  // the roster is read every 10 s
			CHECK(!Find(app, "Ghost"));
			int specialists = 0;
			for (const auto& m : app.Members()) specialists += m.name == "Ballistic Weapons Specialist";
			CHECK(specialists == 2);
			int aldens = 0;
			for (const auto& m : app.Members()) aldens += m.name == "Alden Clarke";
			CHECK(aldens == 1 && Find(app, "Alden Clarke")->id == 0x9004);
			CHECK(!Find(app, "Outpost Robot"));
			CHECK(!Find(app, "Stale Flag") || !Find(app, "Stale Flag")->active);
			CHECK(Find(app, "Real Follower") && Find(app, "Real Follower")->active && !Find(app, "Real Follower")->temporary);
			host.world.erase(0x9007);
			host.world.erase(0x9008);
			host.roster = roster;
		}

		// a dismiss command from the ini: the menu shows it, and it asks first
		{
			const std::string ini = Config::DefaultText() + "\n[commands]\ndismiss = cqf TGAH \"Dismiss\" {id}\n";
			WriteFile(std::filesystem::path(host.dir) / kIniName, ini);
			App app2(host);
			app2.Start();
			Open(app2);
			CHECK(app2.CurrentConfig().Has(Cmd::kDismiss));
			CHECK(app2.SelectedId() == 0x5987);  // the main companion comes first
			Key(app2, kEnter);
			Key(app2, kUp);     // wraps to the last item: Entlassen
			host.dialogTag.clear();
			Key(app2, kEnter);  // runs at once
			CHECK(host.dialogTag.empty());
			CHECK(host.console.back() == "cqf TGAH \"Dismiss\" 00005987" && app2.MainId() == 0);
			Save(host, "squad_6_holding_de.png");
			WriteFile(std::filesystem::path(host.dir) / kIniName, Config::DefaultText());
			// without The Gang's All Here: dismiss cannot run, a dialog says so
			host.forms.clear();
			App app3(host);
			app3.Start();
			Open(app3);
			host.console.clear();
			host.dialogTag.clear();
			Key(app3, kEnter);
			Key(app3, kUp);  // Entlassen
			Key(app3, kEnter);
			CHECK(host.console.empty() && host.dialogTag == "info");
			host.forms = { { "TGAH_TerminalSystemQuest", 0x0A000884 }, { "TGAH_Companions", 0x0A000883 } };
		}

		// combat, the crew tab, in English (switched in the settings)
		app.OnEvent({ kClose, "", 0, 0, "" });
		Open(app, "settings");
		Key(app, kRight);  // language: English
		CHECK(host.store[kGlobal]["settings"].find("\"language\":2") != std::string::npos);
		app.OnEvent({ kClose, "", 0, 0, "" });
		Open(app);
		host.combat = true;
		host.world[0x7001].combat = true;
		host.world[0x7002].combat = true;
		Tick(app);
		Save(host, "squad_3_combat_en.png");

		// settings (from the phone's app settings)
		app.OnEvent({ kClose, "", 0, 0, "" });
		Open(app, "settings");
		CHECK(app.CurrentView() == App::View::kSettings);
		Key(app, kLeft);  // back to German
		Key(app, kDown);
		Key(app, kRight);  // home screen line off
		CHECK(host.widget.empty());
		Save(host, "squad_4b_settings_hint_de.png");
		Key(app, kDown);
		Key(app, kDown);
		Key(app, kRight);  // text input: controller
		CHECK(host.store[kGlobal]["settings"].find("\"textInput\":1") != std::string::npos);
		Key(app, kLeft);
		Key(app, kLeft);  // keyboard
		CHECK(host.store[kGlobal]["settings"].find("\"textInput\":2") != std::string::npos);
		Key(app, kDown);  // fix following (whole squad): runs the TGAH repair for each member
		host.console.clear();
		Key(app, kEnter);
		CHECK(!host.console.empty() && host.console.front().find("TryStopFollowingFix") != std::string::npos);
		Save(host, "squad_4_settings_de.png");
		Key(app, kDown);  // record surroundings (test for the map)
		Key(app, kEnter);
		CHECK(host.probes == 1);
		Save(host, "squad_4c_probe_de.png");
		CHECK(Key(app, kBack) == 0);  // back to the phone's settings

		// the settings button right of the squad's commands opens the settings in the app
		app.OnEvent({ kClose, "", 0, 0, "" });
		Open(app);
		for (int i = 0; i < 10; ++i) Key(app, kUp);
		for (int i = 0; i < 8; ++i) Key(app, kRight);
		CHECK(app.FocusButton() == 4);  // Folgen, Position halten, Sammeln, Alle entlassen, Einstellungen
		Save(host, "squad_8_settings_button_de.png");
		Key(app, kEnter);
		CHECK(app.CurrentView() == App::View::kSettings);
		CHECK(Key(app, kBack) == 1 && app.CurrentView() == App::View::kSquad);
		Key(app, kDown);
		CHECK(app.FocusButton() == -1);

		// a nearly square screen (a datapad-like phone model): same proportions, more rows
		app.OnEvent({ kClose, "", 0, 0, "" });
		host.w = 1332, host.h = 990;
		Open(app);
		Save(host, "squad_9_square_de.png");
		CHECK(host.timers["anim"] == 50);

		// the phone of the first test: 636 x 566 (screen_aspect 0.88, rotated)
		app.OnEvent({ kClose, "", 0, 0, "" });
		CHECK(host.timers["anim"] == 0);
		host.w = 636, host.h = 566;
		Open(app);
		Save(host, "squad_10_small_de.png");
		Key(app, kRight);
		Save(host, "squad_10b_small_squads_de.png");
		Key(app, kRight);
		for (int i = 0; i < 2; ++i) Key(app, kDown);  // Barrett, Heller, Lyria
		for (int i = 0; i < 14; ++i) app.OnEvent({ kTimer, "anim", 0, 0, "" });
		Save(host, "squad_11_small_long_name_de.png");

		// upright screen
		app.OnEvent({ kClose, "", 0, 0, "" });
		host.w = 756, host.h = 1240;
		Open(app);
		Save(host, "squad_7_upright_de.png");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2) {
		std::printf("SquadTest <scratch folder> [font file]\n");
		return 2;
	}
	g_scratch = std::filesystem::path(argv[1]);
	std::filesystem::create_directories(g_scratch);
	if (argc > 2) SetFontSearch({ argv[2] });
	TestConfig();
	TestApp();
	TestEmpty();
	std::printf("%d of %d checks failed\n", g_failed, g_checks);
	return g_failed ? 1 : 0;
}
