// StarPhone Squad Link: the SFSE plugin. Gets the StarPhone Pro Max API (include/StarPhoneAPI.h), registers the app and
// connects the phone and the game to the Squad Link core (src/core/app.h).
//
// The game side: followers are the actors with the game's teammate flag in the high process list; health, bleedout,
// combat and the "locked in" value are read from each actor. Commands are console lines (from StarPhoneSquadLink.ini),
// run through the same native function StarPhone Pro Max uses for its own "call companion" (Debug.ExecuteConsole).
//
// Threads: the phone calls OnEvent on the game thread. Pictures are drawn on one worker thread; the app itself only
// runs under g_lock.

#include "RE/Starfield.h"
#include "SFSE/SFSE.h"

#include "StarPhoneAPI.h"
#include "core/app.h"
#include "core/util.h"
#include "win/input.h"
#include "win/lang.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>

namespace
{
	constexpr const char* kPhoneIni = "Data\\SFSE\\Plugins\\PhoneTest.ini";
	constexpr const char* kDataDir = "Data\\SFSE\\Plugins";

	// Debug.ExecuteConsole (native, as StarPhone Pro Max calls it: src/stats.cpp kExecuteConsole)
	constexpr REL::ID kExecuteConsole{ 117306 };

	const StarPhoneAPI* g_api = nullptr;
	int32_t             g_app = -1;
	std::mutex          g_lock;  // the app's state

	bool Has(std::size_t a_offset) { return g_api && g_api->size >= a_offset + sizeof(void*); }
#define HAS(fn) Has(offsetof(StarPhoneAPI, fn))

	void RunConsole(const std::string& a_line)
	{
		REX::INFO("console: {}", a_line);
		RE::BSFixedString text{ a_line.c_str() };
		using fn_t = void (*)(void*, std::uint32_t, void*, const RE::BSFixedString*);
		reinterpret_cast<fn_t>(kExecuteConsole.address())(nullptr, 0, nullptr, &text);
	}

	// ---- the game: followers and their state ----

	RE::ActorValueInfo* LockedInfo(const std::string& a_editorId)
	{
		static std::string         name;
		static RE::ActorValueInfo* info = nullptr;
		static bool                tried = false;
		if (!tried || name != a_editorId) {
			tried = true;
			name = a_editorId;
			info = a_editorId.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::ActorValueInfo>(a_editorId.c_str());
			REX::INFO("locked-in value '{}': {}", a_editorId, info ? "found" : "not found");
		}
		return info;
	}

	// the game's follower state (SQ_FollowersScript: actor value FollowerState, iFollower_Com_Wait / _Follow)
	struct FollowerState
	{
		RE::ActorValueInfo* av = nullptr;
		float               wait = -1, follow = -1;
		bool                ok = false;
	};

	const FollowerState& Followers()
	{
		static FollowerState fs;
		static bool          tried = false;
		if (!tried) {
			tried = true;
			fs.av = RE::TESForm::LookupByEditorID<RE::ActorValueInfo>("FollowerState");
			auto* wait = RE::TESForm::LookupByEditorID<RE::TESGlobal>("iFollower_Com_Wait");
			auto* follow = RE::TESForm::LookupByEditorID<RE::TESGlobal>("iFollower_Com_Follow");
			if (wait) fs.wait = wait->GetValue();
			if (follow) fs.follow = follow->GetValue();
			fs.ok = fs.av && wait && follow;
			REX::INFO("follower state: {} (wait {}, follow {})", fs.ok ? "found" : "not found", fs.wait, fs.follow);
		}
		return fs;
	}

	std::vector<RE::TESFaction*> CrewFactions();

	Squad::Live Read(RE::Actor* a_actor, RE::Actor* a_player, bool a_loaded, RE::ActorValueInfo* a_health, RE::ActorValueInfo* a_locked)
	{
		Squad::Live l;
		l.id = a_actor->GetFormID();
		if (const char* n = a_actor->GetDisplayFullName()) l.name = n;
		l.teammate = a_actor->boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate);
		l.dead = a_actor->IsDead();
		l.down = a_actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kInBleedoutAnimation);
		l.loaded = a_loaded;
		l.combat = a_loaded && a_actor->IsInCombat();
		if (a_health) {
			const float cur = a_actor->GetActorValue(*a_health), max = a_actor->GetPermanentActorValue(*a_health);
			if (max > 0) l.health = std::clamp(cur / max, 0.0f, 1.0f);
		}
		if (a_locked) l.locked = a_actor->GetActorValue(*a_locked) > 0;
		for (auto* f : CrewFactions()) l.crew = l.crew || a_actor->IsInFaction(f);
		if (const auto* npc = a_actor->GetNPC()) {
			l.unique = npc->IsUnique();
			l.base = npc->GetFormID();
		}
		// the same checks as the TGAH terminal (TerminalSystemQuestScript: IsActiveFollower, IsCompanion, FillCrewAliases)
		{
			static RE::ActorValueInfo* active = RE::TESForm::LookupByEditorID<RE::ActorValueInfo>("FOL_ActiveFollower");
			static RE::ActorValueInfo* companion = RE::TESForm::LookupByEditorID<RE::ActorValueInfo>("COM_AvailableCompanion");
			static RE::BGSKeyword*     elite = RE::TESForm::LookupByEditorID<RE::BGSKeyword>("Crew_CrewTypeElite");
			static RE::BGSKeyword*     generic = RE::TESForm::LookupByEditorID<RE::BGSKeyword>("Crew_CrewTypeGeneric");
			static const bool logged = (REX::INFO("tgah checks: FOL_ActiveFollower {}, COM_AvailableCompanion {}, crew keywords {}", active != nullptr,
											companion != nullptr, elite && generic),
				true);
			(void)logged;
			if (active) l.follower = a_actor->GetActorValue(*active) == 1.0f ? 1 : 0;
			if (companion && elite && generic)
				l.listed = a_actor->GetActorValue(*companion) == 1.0f || a_actor->HasKeyword(elite) || a_actor->HasKeyword(generic) ? 1 : 0;
		}
		if (const auto& fs = Followers(); fs.ok) {
			const float v = a_actor->GetActorValue(*fs.av);
			l.waiting = v == fs.wait ? 1 : v == fs.follow ? 0 : -1;
		}
		if (a_loaded && a_player && a_actor->parentCell && a_player->parentCell) {
			const auto  p = a_actor->GetPosition(), q = a_player->GetPosition();
			const float dx = p.x - q.x, dy = p.y - q.y, dz = p.z - q.z;
			l.distance = std::sqrt(dx * dx + dy * dy + dz * dz);  // Starfield's units are metres
		}
		return l;
	}

	bool GameLive(const std::vector<uint32_t>& a_ids, const std::string& a_lockedAv, bool& a_combat, std::vector<Squad::Live>& a_out)
	{
		a_out.clear();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return false;
		auto* avs = RE::ActorValue::GetSingleton();
		auto* health = avs ? avs->health : nullptr;
		auto* locked = LockedInfo(a_lockedAv);
		a_combat = player->IsInCombat();

		std::set<uint32_t> seen;
		if (auto* lists = RE::ProcessLists::GetSingleton()) {
			for (const auto& h : lists->highActorHandles) {
				const auto ptr = h.get();
				RE::Actor* a = ptr.get();
				if (!a || a == player || a->IsDeleted()) continue;
				static RE::ActorValueInfo* active = RE::TESForm::LookupByEditorID<RE::ActorValueInfo>("FOL_ActiveFollower");
				const bool teammate = a->boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate) || (active && a->GetActorValue(*active) == 1.0f);
				if (!teammate && !std::binary_search(a_ids.begin(), a_ids.end(), a->GetFormID())) continue;
				a_out.push_back(Read(a, player, true, health, locked));
				seen.insert(a->GetFormID());
			}
		}
		// members we know who are elsewhere
		for (const auto id : a_ids) {
			if (seen.count(id)) continue;
			auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
			if (!a || a == player || a->IsDeleted()) continue;
			a_out.push_back(Read(a, player, false, health, locked));
		}
		return true;
	}

	// ---- hired crew and recruited companions anywhere (ship, outposts, unassigned) ----
	// The game puts them in factions: CurrentCrewFaction (Starfield.esm 00014312, as The Gang's All Here checks hired
	// crew), AvailableCrewFaction (SQ_CrewScript) and PotentialCrewFaction (SQ_CompanionsScript, recruited
	// companions). Unloaded actors are found in the game's map of all forms (as StarPhone Pro Max finds its outpost
	// beacons: src/stats.cpp ScanBeacons).
	constexpr REL::ID          kAllForms{ 883341 };
	std::vector<std::uint32_t> g_rosterIds;     // actor references (cleared when a save loads)
	std::vector<std::uint32_t> g_assignRefs;    // references with a crew list: ships, outposts (cleared too)

	// as StarPhone Pro Max reads a ship's crew (src/stats.cpp CrewHandles): extra data 0xE2 on the reference holds
	// the handles of the crew assigned to it; outposts keep their crew the same way
	constexpr REL::ID kFindExtra{ 37878 };
	constexpr REL::ID kLookupHandle{ 35638 };
	constexpr REL::ID kReleaseRef{ 38742 };

	const void* CrewExtra(const RE::TESForm* a_ref)
	{
		void* list = *reinterpret_cast<void* const*>(reinterpret_cast<const std::uint8_t*>(a_ref) + 0xC8);
		if (!list) return nullptr;
		using fn_t = void* (*)(void*, std::uint8_t);
		return reinterpret_cast<fn_t>(kFindExtra.address())(list, 0xE2);
	}

	std::vector<std::uint32_t> CrewHandles(const RE::TESForm* a_ref)
	{
		std::vector<std::uint32_t> out;
		const auto*                extra = static_cast<const std::uint8_t*>(CrewExtra(a_ref));
		if (!extra) return out;
		const auto  n = *reinterpret_cast<const std::uint32_t*>(extra + 0x18);
		const auto* h = *reinterpret_cast<const std::uint32_t* const*>(extra + 0x20);
		for (std::uint32_t i = 0; h && i < n && i < 256; ++i) out.push_back(h[i]);
		return out;
	}

	std::uint32_t HandleToId(std::uint32_t a_handle)
	{
		void* ref = nullptr;
		using fn_t = void** (*)(void**, const std::uint32_t*);
		reinterpret_cast<fn_t>(kLookupHandle.address())(&ref, &a_handle);
		if (!ref) return 0;
		const std::uint32_t id = static_cast<RE::TESForm*>(ref)->GetFormID();
		using rel_t = void (*)(void*);
		reinterpret_cast<rel_t>(kReleaseRef.address())(ref);
		return id;
	}

	std::vector<RE::TESFaction*> CrewFactions()
	{
		static std::vector<RE::TESFaction*> out;
		static bool                         tried = false;
		if (!tried) {
			tried = true;
			if (auto* f = RE::TESForm::LookupByID<RE::TESFaction>(0x00014312)) out.push_back(f);
			// crew only: the follower factions hold quest followers too (Alden Clarke and his copies)
			for (const char* edid : { "CurrentCrewFaction", "AvailableCrewFaction", "PotentialCrewFaction" })
				if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(edid); f && std::find(out.begin(), out.end(), f) == out.end())
					out.push_back(f);
			REX::INFO("crew factions: {}", out.size());
			for (auto* f : out) REX::INFO("  faction {:08X} '{}'", f->GetFormID(), f->GetFormEditorID() ? f->GetFormEditorID() : "");
		}
		return out;
	}

	std::string LocationName(RE::TESObjectREFR* a_ref)
	{
		RE::BGSLocation* loc = a_ref->GetCurrentLocation();
		if (!loc) loc = a_ref->GetEditorLocation();
		const char* n = loc ? loc->GetFullName() : nullptr;
		return n ? n : "";
	}

	void GameRoster(std::vector<Squad::CrewInfo>& a_out)
	{
		a_out.clear();
		auto*      player = RE::PlayerCharacter::GetSingleton();
		const auto factions = CrewFactions();
		auto*      map = *reinterpret_cast<std::uint8_t**>(kAllForms.address());
		if (!player || !map) return;
		// the actor references: from one pass over all forms, again every five minutes (persistent actors are in the
		// map from the start; the pass is too slow to repeat every few seconds)
		auto&      ids = g_rosterIds;
		static std::chrono::steady_clock::time_point scanned{};
		const auto now = std::chrono::steady_clock::now();
		if (ids.empty() || now - scanned > std::chrono::minutes(5)) {
			ids.clear();
			g_assignRefs.clear();
			scanned = now;
			// the outpost beacon (Starfield.esm, as StarPhone Pro Max finds outposts: src/stats.cpp kBeaconBase)
			const auto* beacon = RE::TESForm::LookupByID(0x002C60E9);
			int         others = 0;
			auto*       lock = reinterpret_cast<RE::BSReadWriteLock*>(map + 0x30);
			lock->LockRead();
			const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(map + 0x10);
			const auto  capacity = *reinterpret_cast<const std::uint64_t*>(map + 0x18);
			for (std::uint64_t i = 0; entries && i < capacity && i < (1ull << 26); ++i) {
				const auto* e = entries + i * 0x18;
				if (*reinterpret_cast<const std::int32_t*>(e + 0x10) == -1) continue;  // empty slot
				const auto* form = *reinterpret_cast<const RE::TESForm* const*>(e + 8);
				if (!form || *reinterpret_cast<const std::uint32_t*>(e) != form->GetFormID()) continue;
				const auto type = form->GetFormType();
				if (type == RE::FormType::kACHR) ids.push_back(form->GetFormID());
				else if (type == RE::FormType::kREFR && beacon) {
					// outpost beacons only: other references carry crew lists too (crew for hire in bars and shops)
					const auto* base = static_cast<const RE::TESObjectREFR*>(form)->GetBaseObject().get();
					if (base == beacon) g_assignRefs.push_back(form->GetFormID());
					else if (CrewExtra(form) && others++ < 40)  // for the log: which other references hold crew
						REX::INFO("roster: crew list on {:08X} (base {:08X}, type {:02X}) not used", form->GetFormID(), base ? base->GetFormID() : 0,
							base ? std::uint32_t(base->GetFormType()) : 0);
				}
			}
			lock->UnlockRead();
			REX::INFO("roster: {} actor references, {} outposts", ids.size(), g_assignRefs.size());
		}
		std::vector<RE::Actor*> actors;
		for (const auto id : ids)
			if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) actors.push_back(a);
		// everyone assigned to a ship or an outpost
		std::set<std::uint32_t> assigned;
		for (const auto rid : g_assignRefs) {
			const auto* ref = RE::TESForm::LookupByID(rid);
			if (!ref) continue;
			for (const auto h : CrewHandles(ref))
				if (const auto id = HandleToId(h)) assigned.insert(id);
		}
		// a check in the log (after each pass over all forms) for the members people miss most
		static std::size_t checked = 0;
		const bool         check = checked != ids.size();
		checked = ids.size();
		for (auto* a : actors) {
			if (a == player || a->IsDeleted()) continue;
			bool        in = assigned.count(a->GetFormID()) > 0;
			std::string which = in ? "A" : "-";
			for (auto* f : factions) {
				const bool m = a->IsInFaction(f);
				in = in || m;
				which += m ? "1" : "0";
			}
			if (check) {
				const char* n = a->GetDisplayFullName();
				const std::string_view name = n ? n : "";
				for (const char* watch : { "Andreja", "Sarah Morgan", "Sam Coe", "Barrett", "Vasco", "Lyria" })
					if (name.find(watch) != std::string_view::npos)
						REX::INFO("roster check: {:08X} '{}' factions {} teammate {} dead {}", a->GetFormID(), name, which,
							a->boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate), a->IsDead());
			}
			if (!in) continue;
			Squad::CrewInfo c;
			c.id = a->GetFormID();
			if (const char* n = a->GetDisplayFullName()) c.name = n;
			if (c.name.empty() || c.name == "Crew" || c.name == "Crew Member") continue;  // generic crew
			c.dead = a->IsDead();
			c.where = LocationName(a);
			a_out.push_back(std::move(c));
		}
		static std::size_t logged = std::size_t(-1);
		if (logged != a_out.size()) {
			logged = a_out.size();
			REX::INFO("roster: {} hired / recruited ({} actors scanned)", a_out.size(), actors.size());
			for (const auto& c : a_out) REX::INFO("  {:08X} '{}' {}{}", c.id, c.name, c.where, c.dead ? " (dead)" : "");
		}
	}


	// ---- test: record the surroundings for the tactical map (reads only, changes nothing) ----
	// Every reference near the player (same interior cell, or the same worldspace outside) with its base form, type,
	// names, position, rotation, scale and the base form's bounds, as CSV under StarPhoneSquadLink\probe\.
	std::string Csv(std::string a_s)
	{
		for (auto& ch : a_s)
			if (ch == '\n' || ch == '\r') ch = ' ';
		if (a_s.find_first_of(",\"") == std::string::npos) return a_s;
		std::string out = "\"";
		for (const char ch : a_s) out += ch == '"' ? std::string("\"\"") : std::string(1, ch);
		return out + "\"";
	}

	std::string GameProbe(const std::string& a_dataDir)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* map = *reinterpret_cast<std::uint8_t**>(kAllForms.address());
		if (!player || !map || !player->parentCell) return {};
		const auto  t0 = std::chrono::steady_clock::now();
		const auto* pcell = player->parentCell;
		const bool  interior = pcell->IsInterior();
		const auto  pp = player->GetPosition();
		constexpr float kRange = 100.0f, kHeight = 50.0f;

		std::string rows;
		int         count = 0, skippedOther = 0;
		auto*       lock = reinterpret_cast<RE::BSReadWriteLock*>(map + 0x30);
		lock->LockRead();
		const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(map + 0x10);
		const auto  capacity = *reinterpret_cast<const std::uint64_t*>(map + 0x18);
		for (std::uint64_t i = 0; entries && i < capacity && i < (1ull << 26); ++i) {
			const auto* e = entries + i * 0x18;
			if (*reinterpret_cast<const std::int32_t*>(e + 0x10) == -1) continue;
			auto* form = *reinterpret_cast<RE::TESForm* const*>(e + 8);
			if (!form || *reinterpret_cast<const std::uint32_t*>(e) != form->GetFormID()) continue;
			const auto type = form->GetFormType();
			if (type != RE::FormType::kREFR && type != RE::FormType::kACHR) continue;
			auto* ref = static_cast<RE::TESObjectREFR*>(form);
			if (ref == player || ref->IsDeleted() || !ref->parentCell) continue;
			const auto* cell = ref->parentCell;
			if (interior ? cell != pcell : (cell->IsInterior() || cell->cellWorldspace != pcell->cellWorldspace)) continue;
			const auto p = ref->GetPosition();
			const float dx = p.x - pp.x, dy = p.y - pp.y, dz = p.z - pp.z;
			if (dx * dx + dy * dy > kRange * kRange || std::fabs(dz) > kHeight) {
				++skippedOther;
				continue;
			}
			const auto  base = ref->GetBaseObject();
			const auto* b = base.get();
			const auto  a = ref->GetAngle();
			const char* bed = b ? b->GetFormEditorID() : nullptr;
			const char* nm = ref->GetDisplayFullName();
			char        buf[512];
			std::snprintf(buf, sizeof(buf), "%08X,%08X,%s,", ref->GetFormID(), b ? b->GetFormID() : 0, b ? RE::FormTypeToString(b->GetFormType()) : "");
			rows += buf;
			rows += Csv(bed ? bed : "") + "," + Csv(nm ? nm : "") + ",";
			std::snprintf(buf, sizeof(buf), "%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.3f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%08X,%d\n", dx, dy, dz, a.x, a.y, a.z, ref->GetScale(),
				b ? b->boundMin.x : 0.f, b ? b->boundMin.y : 0.f, b ? b->boundMin.z : 0.f, b ? b->boundMax.x : 0.f, b ? b->boundMax.y : 0.f,
				b ? b->boundMax.z : 0.f, cell->GetFormID(), ref->IsDisabled() ? 1 : 0);
			rows += buf;
			++count;
		}
		lock->UnlockRead();

		const char* cellEd = pcell->GetFormEditorID();
		const char* wsEd = pcell->cellWorldspace ? pcell->cellWorldspace->GetFormEditorID() : nullptr;
		char        head[1024];
		std::snprintf(head, sizeof(head),
			"# StarPhoneSquadLink probe v1\n# player %.2f %.2f %.2f angle %.4f %.4f %.4f\n# cell %08X '%s' %s, worldspace '%s', location '%s'\n# range %.0f m, height %.0f m\n",
			pp.x, pp.y, pp.z, player->GetAngleX(), player->GetAngleY(), player->GetAngleZ(), pcell->GetFormID(), cellEd ? cellEd : "",
			interior ? "interior" : "exterior", wsEd ? wsEd : "", LocationName(player).c_str(), kRange, kHeight);
		std::string text = head;
		text += "ref,base,type,edid,name,dx,dy,dz,ax,ay,az,scale,minx,miny,minz,maxx,maxy,maxz,cell,disabled\n" + rows;

		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm    tm{};
		localtime_s(&tm, &now);
		char name[64];
		std::strftime(name, sizeof(name), "umgebung-%Y%m%d-%H%M%S.csv", &tm);
		const auto dir = Squad::PathFromUtf8(a_dataDir) / "StarPhoneSquadLink" / "probe";
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		const bool ok = Squad::WriteFile(dir / name, text);
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
		REX::INFO("probe: {} references near the player ({} elsewhere in range of the cell skipped), {} ms, {} {}", count, skippedOther, ms,
			ok ? "written to" : "could not write", Squad::Utf8(dir / name));
		return ok ? std::to_string(count) + " " + name : std::string();
	}

	// one worker thread for drawing
	class Worker
	{
	public:
		void Post(Squad::Job a_job)
		{
			{
				std::lock_guard lk(m_lock);
				m_jobs.push_back(std::move(a_job));
				if (!m_started) {
					m_started = true;
					std::thread([this]() { Run(); }).detach();
				}
			}
			m_cv.notify_one();
		}

	private:
		void Run()
		{
			while (true) {
				Squad::Job job;
				{
					std::unique_lock lk(m_lock);
					m_cv.wait(lk, [this]() { return !m_jobs.empty(); });
					job = std::move(m_jobs.front());
					m_jobs.pop_front();
				}
				try {
					auto then = job();
					if (then) {
						std::lock_guard lk(g_lock);
						then();
					}
				} catch (const std::exception& e) {
					REX::ERROR("job failed: {}", e.what());
				} catch (...) {
					REX::ERROR("job failed");
				}
			}
		}

		std::mutex              m_lock;
		std::condition_variable m_cv;
		std::deque<Squad::Job>  m_jobs;
		bool                    m_started = false;
	};

	// ---- the game's controls while a squad's name is typed: an input enable layer of our own (as StarPhone Notes) ----

	RE::BSInputEnableLayer* g_layer = nullptr;
	bool                    g_blocked = false;
	bool                    g_openedForSave = false;

	void BlockGame(bool a_block, bool a_force = false)
	{
		if (a_block == g_blocked && !a_force) return;
		auto* mgr = RE::BSInputEnableManager::GetSingleton();
		if (!mgr) return;
		if (!g_layer && !mgr->AllocateNewLayer(&g_layer, "StarPhoneSquadLink")) {
			REX::WARN("input: could not allocate an input enable layer");
			return;
		}
		using UF = RE::USER_EVENT_FLAG;
		using OF = RE::OTHER_EVENT_FLAG;
		const auto user = UF::Walking | UF::Looking | UF::Activation | UF::TabMenuMaybe | UF::Console | UF::POVSwitch | UF::Fighting |
		                  UF::Sneaking | UF::Menu | UF::WheelZoom | UF::Jumping;
		const auto other = OF::Journal | OF::Activate | OF::FastTravel | OF::CamSwitch | OF::VATS | OF::Favorites | OF::PipboyLight |
		                   OF::ZKey | OF::Running | OF::Sprinting | OF::HandScanner | OF::Takeoff | OF::Inventory | OF::GravJump |
		                   OF::FarTravel;
		g_layer->EnableUserEvent(user, !a_block, RE::USER_EVENT_SENDER_ID::Script);
		g_layer->EnableOtherEvent(other, !a_block, RE::USER_EVENT_SENDER_ID::Script);
		g_blocked = a_block;
		REX::INFO("input: game controls {}", a_block ? "off (typing)" : "on again");
	}

	class PhoneHost : public Squad::Host
	{
	public:
		void SetPage(const std::string& a_json) override
		{
			if (g_api->SetPage(g_app, a_json.c_str()) != 0) REX::WARN("the phone refused a page (see PhoneTest.log)");
		}

		void SetImage(const std::string& a_name, const Squad::Image* a_image) override
		{
			if (a_image && !a_image->Empty()) g_api->SetImage(g_app, a_name.c_str(), a_image->rgba.data(), a_image->w, a_image->h);
			else g_api->SetImage(g_app, a_name.c_str(), nullptr, 0, 0);
		}

		bool StoreGet(int a_scope, const std::string& a_key, std::string& a_value) override
		{
			std::string buf(8192, '\0');
			int32_t     n = g_api->StoreGet(g_app, a_scope, a_key.c_str(), buf.data(), uint32_t(buf.size()));
			if (n < 0) return false;
			if (std::size_t(n) >= buf.size()) {
				buf.assign(std::size_t(n) + 1, '\0');
				n = g_api->StoreGet(g_app, a_scope, a_key.c_str(), buf.data(), uint32_t(buf.size()));
				if (n < 0) return false;
			}
			a_value.assign(buf.c_str());
			return true;
		}

		bool StoreSet(int a_scope, const std::string& a_key, const std::string* a_value) override
		{
			return g_api->StoreSet(g_app, a_scope, a_key.c_str(), a_value ? a_value->c_str() : nullptr) == 0;
		}

		void Fetch(const std::string& a_key, const std::string& a_tag) override
		{
			if (HAS(Fetch)) g_api->Fetch(g_app, a_key.c_str(), a_tag.c_str());
		}

		bool Live(const std::vector<uint32_t>& a_ids, const std::string& a_lockedAv, bool& a_combat, std::vector<Squad::Live>& a_out) override
		{
			return GameLive(a_ids, a_lockedAv, a_combat, a_out);
		}

		void Roster(std::vector<Squad::CrewInfo>& a_out) override { GameRoster(a_out); }

		void Console(const std::string& a_line) override { RunConsole(a_line); }

		bool FormId(const std::string& a_editorId, uint32_t& a_id) override
		{
			const auto* form = RE::TESForm::LookupByEditorID(a_editorId.c_str());
			a_id = form ? form->GetFormID() : 0;
			REX::INFO("form '{}': {:08X}", a_editorId, a_id);
			return a_id != 0;
		}

		bool GlobalValue(const std::string& a_editorId, float& a_v) override
		{
			auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(a_editorId.c_str());
			if (g) a_v = g->GetValue();
			REX::INFO("global '{}': {}", a_editorId, g ? std::to_string(a_v) : std::string("not found"));
			return g != nullptr;
		}

		void SetTimer(const std::string& a_tag, uint32_t a_ms, bool a_repeat) override { g_api->SetTimer(g_app, a_tag.c_str(), a_ms, a_repeat ? 1 : 0); }

		void SetWidget(const std::string& a_text) override
		{
			if (HAS(SetWidget)) g_api->SetWidget(g_app, a_text.c_str());
		}

		void Notify(const std::string& a_title, const std::string& a_text) override { g_api->Notify(g_app, a_title.c_str(), a_text.c_str()); }

		void Dialog(const std::string& a_tag, const std::string& a_title, const std::string& a_text, const std::string& a_b0, const std::string& a_b1) override
		{
			g_api->OpenDialog(g_app, a_tag.c_str(), a_title.c_str(), a_text.c_str(), a_b0.empty() ? nullptr : a_b0.c_str(),
				a_b1.empty() ? nullptr : a_b1.c_str());
		}

		double Seconds() override
		{
			static const auto t0 = std::chrono::steady_clock::now();
			return 1.0 + std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		}

		bool Capture(bool a_on) override
		{
			BlockGame(a_on);
			return WinInput::Capture(a_on);
		}

		std::vector<Squad::Typed> TakeTyped() override { return WinInput::Take(); }

		uint32_t PadButtons() override { return WinInput::PadButtons(); }

		void Keyboard(const std::string& a_tag, const std::string& a_hint, const std::string& a_text, int a_max) override
		{
			g_api->OpenKeyboard(g_app, a_tag.c_str(), a_hint.c_str(), a_text.c_str(), a_max);
		}

		void Sound(const std::string& a_name) override { g_api->Sound(g_app, a_name.c_str()); }


		bool PreferGerman() override
		{
			if (HAS(LanguageCode)) {
				const char* code = g_api->LanguageCode();
				if (code && std::string_view(code) == "de") return true;
			}
			return WinLang::GermanWindows();
		}

		void Post(Squad::Job a_job) override { m_worker.Post(std::move(a_job)); }

		void Log(const std::string& a_text) override { REX::INFO("{}", a_text); }

		std::string DataDir() override { return kDataDir; }
		std::string Probe() override { return GameProbe(kDataDir); }

		// The canvas page fills the phone's screen under the status bar. Its size follows PhoneTest.ini the way the
		// phone works it out (Ui::Render / StatusBar of StarPhone Pro Max): the 756 x 1332 texture, screen_rotate,
		// screen_aspect (visible height / width) and screen_inset_*. As in StarPhone Notes.
		void CanvasSize(int& a_w, int& a_h) override
		{
			const auto now = std::chrono::steady_clock::now();
			if (m_sizeW > 0 && now < m_sizeUntil) {
				a_w = m_sizeW, a_h = m_sizeH;
				return;
			}
			int   rotate = 0;
			float aspect = 1.0f, inset[4] = { 0, 0, 0, 0 };  // left, top, right, bottom
			if (const auto ini = Squad::ReadFile(std::filesystem::path(kPhoneIni), 1u << 20)) {
				static constexpr const char* kInsets[4] = { "screen_inset_left=", "screen_inset_top=", "screen_inset_right=", "screen_inset_bottom=" };
				for (auto line : Squad::Split(*ini, '\n')) {
					line = Squad::Trim(line);
					if (line.rfind("screen_rotate=", 0) == 0) rotate = std::atoi(line.c_str() + 14);
					else if (line.rfind("screen_aspect=", 0) == 0) aspect = float(std::atof(line.c_str() + 14));
					for (int k = 0; k < 4; ++k) {
						const std::size_t n = std::strlen(kInsets[k]);
						if (line.rfind(kInsets[k], 0) == 0) inset[k] = std::clamp(float(std::atof(line.c_str() + n)), 0.0f, 0.45f);
					}
				}
			}
			aspect = std::clamp(aspect, 0.2f, 5.0f);
			rotate = ((rotate % 360) + 360) % 360 / 90 * 90;
			const bool sideways = rotate == 90 || rotate == 270;
			const int  cw = sideways ? 1332 : 756;
			const int  ch = std::max(16, int(std::lround(float(cw) * aspect)));
			const int  ix = std::clamp(int(float(cw) * inset[0]), 0, cw - 16), iy = std::clamp(int(float(ch) * inset[1]), 0, ch - 16);
			const int  iw = std::max(16, cw - ix - int(float(cw) * inset[2])), ih = std::max(16, ch - iy - int(float(ch) * inset[3]));
			// the status bar: y = H * 0.018, text f = max(14, H * 0.04), its rule at y + f * 1.45, content from rule + 1
			const float H = float(ih);
			const int   statusBottom = int(H * 0.018f) + int(std::max(14.0f, H * 0.04f) * 1.45f) + 1;
			a_w = iw;
			a_h = std::max(16, ih - statusBottom);
			if (a_w != m_sizeW || a_h != m_sizeH) REX::INFO("canvas {} x {} (rotate {}, aspect {:.3f})", a_w, a_h, rotate, aspect);
			m_sizeW = a_w, m_sizeH = a_h;
			m_sizeUntil = now + std::chrono::seconds(2);
		}

	private:
		Worker                                m_worker;
		int                                   m_sizeW = 0, m_sizeH = 0;
		std::chrono::steady_clock::time_point m_sizeUntil{};
	};

	PhoneHost*  g_host = nullptr;
	Squad::App* g_squad = nullptr;

	int32_t OnEvent(void*, const StarPhoneEvent* a_ev)
	{
		if (!a_ev || !g_squad) return 0;
		Squad::Event ev;
		ev.type = int(a_ev->type);
		ev.target = a_ev->target ? a_ev->target : "";
		ev.key = a_ev->key;
		ev.value = a_ev->value;
		if (a_ev->size >= offsetof(StarPhoneEvent, text) + sizeof(const char*) && a_ev->text) ev.text = a_ev->text;
		std::lock_guard lk(g_lock);
		return g_squad->OnEvent(ev);
	}

	// a load may bring another character
	class SaveLoadSink : public RE::BSTEventSink<RE::SaveLoadEvent>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::SaveLoadEvent& a_event, RE::BSTEventSource<RE::SaveLoadEvent>*) override
		{
			using Op = RE::SaveLoadEvent::OpType;
			using St = RE::SaveLoadEvent::Status;
			const auto op = a_event.opType;
			const bool load = op == Op::kLoadMostRecent || op == Op::kQuickload || op == Op::kLoad || op == Op::kLoadNamedFile;
			const bool save = op == Op::kAutosave || op == Op::kQuicksave || op == Op::kManualSave || op == Op::kExitSaveToMainMenu ||
			                  op == Op::kExitSaveToDesktop;
			if (save) {
				// a save while typing: the controls on in it (as StarPhone Notes)
				if (a_event.status == St::kBegin && g_blocked) {
					BlockGame(false);
					g_openedForSave = true;
				} else if (a_event.status != St::kBegin && g_openedForSave) {
					g_openedForSave = false;
					if (WinInput::Capturing()) BlockGame(true);
				}
			}
			if (load && a_event.status == St::kBegin) {
				std::lock_guard lk(g_lock);
				g_rosterIds.clear();
				if (g_squad) g_squad->OnGameLoad();
			} else if (load && a_event.status == St::kLoadSucceeded) {
				BlockGame(false, true);  // the loaded save may hold our layer with the controls off
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
	SaveLoadSink g_saveLoadSink;

	void OnMessage(SFSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) return;
		if (a_msg->type == SFSE::MessagingInterface::kPostDataLoad) {
			if (auto* src = RE::SaveLoadEvent::GetEventSource()) {
				src->RegisterSink(&g_saveLoadSink);
				REX::INFO("saveload: listening");
			}
			return;
		}
		if (a_msg->type != SFSE::MessagingInterface::kPostLoad) return;
		const auto phone = REX::W32::GetModuleHandleW(L"PhoneTest.dll");
		const auto get = phone ? reinterpret_cast<StarPhone_GetAPI_t>(REX::W32::GetProcAddress(phone, "StarPhone_GetAPI")) : nullptr;
		g_api = get ? get(STARPHONE_API_VERSION) : nullptr;
		if (!g_api || !HAS(Fetch)) {
			REX::WARN("StarPhone Pro Max not found (or too old): no Squad Link app");
			g_api = nullptr;
			return;
		}
		WinInput::SetLog([](const std::string& a) { REX::INFO("{}", a); });

		StarPhoneAppDesc d{};
		d.size = sizeof(d);
		d.id = Squad::kAppId;
		d.name_zh = "Squad Link";
		d.name_en = "Squad Link";
		d.icon = 0xE716;  // Contact / people (Segoe Fluent Icons)
		d.drain = 0.06f;
		d.dir = nullptr;
		d.on_event = OnEvent;
		d.flags = STARPHONE_APP_HAS_SETTINGS;
		g_app = g_api->RegisterApp(&d);
		if (g_app < 0) {
			REX::ERROR("the phone did not add the app (too many apps?)");
			return;
		}
		REX::INFO("registered with the phone as app {} (Squad Link {})", g_app, Squad::kVersion);

		g_host = new PhoneHost();  // lives as long as the game
		std::lock_guard lk(g_lock);
		g_squad = new Squad::App(*g_host);
		g_squad->Start();
	}
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* a_sfse)
{
	SFSE::Init(a_sfse);
	if (const auto* msg = SFSE::GetMessagingInterface(); !msg || !msg->RegisterListener(OnMessage)) {
		REX::ERROR("could not register for SFSE messages");
	}
	return true;
}
