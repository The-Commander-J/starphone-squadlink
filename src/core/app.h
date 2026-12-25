// The Squad Link app: the squad (following companions and crew) with their condition and combat state, the members
// that are not along, commands for the whole squad and for each member. It talks to the phone and the game only
// through Host, so the tests can drive it without the game.
//
// Threads: every App function runs under the caller's lock (the plugin holds one mutex for events). Pictures are
// drawn on the worker (Host::Post); the newest picture wins.
#pragma once

#include "core/draw.h"
#include "core/squad.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace Squad
{
	inline constexpr const char* kAppId = "commanderj.squadlink";
	inline constexpr const char* kVersion = "0.1.0";
	inline constexpr const char* kIniName = "StarPhoneSquadLink.ini";

	// the phone's event numbers and keys (StarPhoneAPI.h)
	enum EventType { kOpen = 1, kClose = 2, kLink = 3, kKeyEvent = 4, kLanguage = 5, kPhone = 6, kText = 7, kDialog = 8, kTimer = 9, kFetch = 10 };
	enum KeyCode { kUp = 1, kDown = 2, kLeft = 3, kRight = 4, kEnter = 5, kBack = 6 };
	enum Scope { kGlobal = 0, kCharacter = 1 };

	// controller buttons (XInput masks)
	enum PadButton : uint32_t { kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000 };

	// a key from the PC keyboard while the app has it (typing a squad's name)
	struct Typed
	{
		enum Kind { kChar, kBackspace, kDelete, kLeft, kRight, kUp, kDown, kHome, kEnd, kEnter, kTab, kEscape };
		Kind        kind = kChar;
		std::string text;  // kChar: the character(s), UTF-8
		bool        ctrl = false, shift = false;
	};

	struct Event
	{
		int         type = 0;
		std::string target;
		int         key = 0;
		int         value = 0;
		std::string text;
	};

	using Job = std::function<std::function<void()>()>;

	class Host
	{
	public:
		virtual ~Host() = default;
		virtual void SetPage(const std::string& a_json) = 0;
		virtual void SetImage(const std::string& a_name, const Image* a_image) = 0;  // any thread
		virtual bool StoreGet(int a_scope, const std::string& a_key, std::string& a_value) = 0;
		virtual bool StoreSet(int a_scope, const std::string& a_key, const std::string* a_value) = 0;  // nullptr removes
		virtual void Fetch(const std::string& a_key, const std::string& a_tag) = 0;                    // answer: kFetch
		// the game now: every teammate, and the actors a_ids (members we know) wherever they are; a_combat = the
		// player is in combat. false: no player (main menu)
		virtual bool Live(const std::vector<uint32_t>& a_ids, const std::string& a_lockedAv, bool& a_combat, std::vector<Squad::Live>& a_out) = 0;
		// hired crew and recruited companions wherever they are (ship, outposts, unassigned)
		virtual void Roster(std::vector<CrewInfo>& a_out) { a_out.clear(); }
		virtual void Console(const std::string& a_line) = 0;
		virtual bool FormId(const std::string& a_editorId, uint32_t& a_id) = 0;  // a form by its editor id (quests)
		virtual bool GlobalValue(const std::string&, float&) { return false; }   // a global variable by its editor id
		virtual void SetTimer(const std::string& a_tag, uint32_t a_ms, bool a_repeat) = 0;  // 0 ms stops it
		virtual void SetWidget(const std::string& a_text) = 0;
		virtual void Notify(const std::string& a_title, const std::string& a_text) = 0;
		virtual void Dialog(const std::string& a_tag, const std::string& a_title, const std::string& a_text, const std::string& a_button0,
			const std::string& a_button1) = 0;
		// the phone's keyboard (A-Z, 0-9, space); the answer comes as kText with a_tag as the target
		virtual void        Keyboard(const std::string&, const std::string&, const std::string&, int) {}
		virtual void        Sound(const std::string& a_name) = 0;
		virtual bool        PreferGerman() = 0;
		virtual void        Post(Job a_job) = 0;
		virtual void        Log(const std::string& a_text) = 0;
		virtual void        CanvasSize(int& a_w, int& a_h) = 0;
		virtual std::string DataDir() = 0;  // UTF-8: the folder with StarPhoneSquadLink.ini and avatars\ (Data\SFSE\Plugins)
		virtual double      Seconds() { return 0; }
		virtual std::string Probe() { return {}; }  // test: record the surroundings to a file; "<count> <file name>", empty if not  // a steady clock (the heart monitor moves with real time)

		// typing on the PC keyboard: on = the keyboard goes to the app (TakeTyped) and the game's controls are off
		virtual bool               Capture(bool) { return false; }
		virtual std::vector<Typed> TakeTyped() { return {}; }
		virtual uint32_t           PadButtons() { return 0; }  // controller buttons held now (PadButton), 0 without one
	};

	struct Settings
	{
		int  language = 0;  // 0 automatic, 1 German, 2 English
		bool widget = true;      // a line on the home screen when someone is critical or down
		bool notifyDown = true;  // a message when someone goes down
		int  textInput = 0;      // naming squads: 0 automatic (controller: the phone's keyboard, else the PC keyboard), 1 controller, 2 keyboard

		std::string Save() const;
		void        Load(const std::string& a_text);
	};

	struct Member
	{
		uint32_t    id = 0;
		std::string name, where;
		Group       group = Group::kCrew;
		bool        active = false;   // in the squad
		bool        holding = false;  // told to hold position (by Squad Link)
		bool        locked = false, dead = false, combat = false, loaded = false;
		bool        temporary = false;  // a quest follower (not a companion or crew): never dismissed, in no squad
		bool        unique = false;     // a named person (generic crew can share a name)
		uint32_t    base = 0;
		int         listed = -1;  // in TGAH's crew list when recruited (see Squad::Live), -1 unknown
		float       health = -1, distance = -1;
		Condition   cond = Condition::kUnknown;
	};

	// a squad the player put together (Alpha, Bravo, ...): kept per character, members by id
	struct SavedSquad
	{
		std::string                                  name;
		int                                          color = 0;  // index into the squad colours
		std::vector<std::pair<uint32_t, std::string>> members;  // id, name (for those not around)
	};

	inline constexpr int kMaxSquads = 6;

	class App
	{
	public:
		explicit App(Host& a_host);

		void Start();  // after registering: settings, the ini, the background check

		// a phone event; the return value is the answer for a key (1 = used)
		int OnEvent(const Event& a_event);

		// the game began loading a save
		void OnGameLoad();

		enum class View { kSquad, kSettings, kNoCharacter };
		View                       CurrentView() const { return m_view; }
		const std::vector<Member>& Members() const { return m_members; }
		const Config&              CurrentConfig() const { return m_config; }
		int                        Tab() const { return m_tab; }
		int                        FocusButton() const { return m_button; }
		uint32_t                   SelectedId() const { return m_selId; }
		bool                       MenuOpen() const { return m_menu; }
		bool                       Typing() const { return m_typing; }
		const std::set<uint32_t>&  Holding() const { return m_holding; }
		uint32_t                   MainId() const { return m_main; }
		const std::string&         Widget() const { return m_widget; }
		const std::vector<SavedSquad>& Squads() const { return m_squads; }
		int                        SquadSel() const { return m_squadSel; }
		int                        SquadOf(uint32_t a_id) const;  // -1: in none
		bool                       SquadActive(int a_squad) const;  // someone of it is along

		enum Tabs { kTabActive = 0, kTabSquads = 1, kTabAvailable = 2, kTabCount = 3 };

	private:
		bool        German() const;
		std::string T(const char* a_de, const char* a_en) const { return German() ? a_de : a_en; }

		void LoadConfig();
		bool LoadCharacter();  // false: no character
		void SaveCharacter();
		void Refresh();        // members from the game
		void Learn(uint32_t a_id, const std::string& a_name);
		void Watch();          // home screen line and the down message

		// the rows of the current tab
		struct ListRow
		{
			enum Kind { kHeading, kMember, kSquad, kNewSquad } kind = kHeading;
			int         index = -1;  // into m_members / m_squads
			std::string label;       // headings
			int         count = 0;
			int         tint = -1;   // -1 none, 0.. squad colours, kTint* below
		};
		static constexpr int kTintConstellation = 100, kTintCrew = 101, kTintActive = 102;
		std::vector<ListRow> TabRows() const;
		bool                 IsSelected(const ListRow& a_row) const;
		void                 Select(const ListRow& a_row);
		const Member*        Selected() const;  // a member row (not on the squads tab)
		void                 FixSelection();

		enum Act { kActCmd, kActAssign, kActRename, kActDelete, kActActivate, kActDeactivate };
		struct Item
		{
			Cmd         cmd = Cmd::kCount;
			std::string label;
			bool        enabled = true, danger = false, good = false;  // good: green (+ Squad)
			Act         act = kActCmd;
			Glyph       glyph = Glyph::kNone;
		};
		std::vector<Item> SquadMenuItems(int a_squad) const;
		std::string       AssignLabel() const;
		void              Assign(uint32_t a_id, int a_squad);
		int               NewSquad();  // -1: no room
		void              Rename(int a_squad);
		void              StopTyping(bool a_keep);
		void              OnTyped(const Typed& a_t);
		void              RunSquadItem(const Item& a_item, int a_squad);
		void              RunGroup(Cmd a_cmd, const std::vector<uint32_t>& a_ids);  // the member command for each
		int               MenuKey(int a_key);
		std::vector<Item> SquadItems() const;
		std::vector<Item> MemberItems(const Member& a_m) const;
		void              RunSquad(Cmd a_cmd);
		bool              FixRow() const;  // the settings offer fixing the squad's following
		void              RunMember(Cmd a_cmd, uint32_t a_id);
		void              NotSetUp(Cmd a_cmd);
		bool              RunLines(const std::vector<std::string>& a_lines);  // false: a line could not run (dialog shown)
		std::string       CmdLabel(Cmd a_cmd, bool a_squad) const;

		int SquadKey(int a_key);
		int SettingsKey(int a_key);

		void  Show();
		void  Redraw();
		Image Avatar(const std::string& a_name, int a_w, int a_h);

		Host&    m_host;
		Settings m_settings;
		Config   m_config;
		View     m_view = View::kSquad;
		bool     m_shown = false, m_settingsFromPhone = false;
		int      m_ticks = 0, m_anim = 0;

		// per character
		bool                            m_charLoaded = false;
		std::string                     m_charName;
		std::map<uint32_t, std::string> m_known;  // members met: id -> name
		std::set<uint32_t>              m_holding;
		uint32_t                        m_main = 0;
		std::vector<SavedSquad>         m_squads;
		std::set<uint32_t>              m_recruited;  // seen as crew or companion (factions, outposts, ship crew not following)
		std::set<uint32_t>              m_temporary;  // seen following as a quest follower (kept out of the available list)
		std::string                     m_tempLog, m_activeLog, m_dupLog, m_unlistedLog, m_probeResult;

		std::vector<CrewInfo> m_crew, m_roster;
		std::vector<Member>   m_members;  // active first
		bool                  m_combat = false;
		std::string           m_combatWho = "?";  // for the log (the first state is logged too)
		std::set<uint32_t>    m_down;  // down at the last check (for the message)
		std::string           m_widget;

		// the squad view
		int      m_tab = 0, m_button = -1;
		uint32_t m_selId = 0;
		bool     m_menu = false;
		int      m_menuSel = 0;
		bool     m_squadMenu = false;  // the open menu is a squad's (else a member's)
		int      m_squadSel = 0;       // the squads tab: a squad, m_squads.size() = "+ New squad"
		int      m_assignPick = -1;    // the member menu's squad line: -1 none, 0.. a squad, -2 a new one
		uint32_t m_pending = 0;  // the member a dialog asks about
		int      m_settingsSel = 0;
		bool     m_fixDone = false;  // the squad's following was just fixed (settings)
		bool     m_typing = false;   // a squad's name on the PC keyboard
		int      m_typingSquad = -1;
		std::string m_typed;
		double   m_animStart = -1;

		std::map<std::string, Image> m_avatars;  // by name (empty: none found)

		// drawing: the newest scene waits for the worker
		std::mutex             m_drawLock;
		std::function<Image()> m_nextDraw;
		bool                   m_drawQueued = false;
		bool                   m_pageSet = false;
	};
}
