// SkyUI_VR-Control_Edit_Uvi
//
// In SkyUI's item menus:
//   - the main-hand stick scrolls the list instead of moving the selection;
//   - Up at the top of the list no longer changes the sorting;
//   - in two-pane menus (container, barter), main-hand left/right switches panes
//     and the off-hand stick only switches categories;
//   - in the quantity box, off-hand left/right changes the amount by 1 and up/down
//     by 5; main-hand left/right changes it by 10 and up/down by 100.
// The off-hand stick still moves the selection one item at a time.
// Each feature, speed and step size can be changed in the INI file (Settings.h).
//
// INI: Data\SKSE\Plugins\SkyUI_VR-Control_Edit_Uvi.ini
// Log: Documents\My Games\Skyrim VR\SKSE\SkyUI_VR-Control_Edit_Uvi.log

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <spdlog/sinks/basic_file_sink.h>

#include "Settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace std::literals;

// ClibDT projects do not get a generated Plugin namespace (same as HMD HUD).
namespace Plugin
{
	inline constexpr std::string_view NAME = "SkyUI_VR-Control_Edit_Uvi"sv;
	inline constexpr std::string_view VERSION = "1.0.0"sv;
}

namespace
{

	// SkyUI menus that show an item list.
	constexpr std::array TRACKED_MENUS{
		"InventoryMenu"sv,
		"ContainerMenu"sv,
		"BarterMenu"sv,
		"GiftMenu"sv,
		"MagicMenu"sv,
		"Crafting Menu"sv,
	};

	// How far a stick must be pushed, in any direction, to count as full tilt.
	// A little under 1, because worn sticks don't always get there.
	constexpr float FULL_TILT = 0.9f;

	// Limits for the movie dump, so a big inventory can't flood the log.
	constexpr int MAX_DUMP_DEPTH = 6;
	constexpr int MAX_DUMP_NODES = 4000;

	// Shared state. Menu events and input events can arrive on different
	// threads, so everything here is guarded by one mutex.
	std::mutex                                   g_lock;
	std::string                                  g_openMenu;     // tracked menu currently open, or empty
	std::unordered_map<std::string, std::string> g_listPaths;    // menu name -> path of its item list

	// Only used on the input thread, apart from the first load before the game starts.
	Settings          g_settings;
	std::atomic<bool> g_reloadSettings{ false };  // set when a menu opens

	// ---- logging ----------------------------------------------------------

	void InitializeLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}

		*path /= std::string(Plugin::NAME) + ".log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);

		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::trace);
		log->flush_on(spdlog::level::trace);

		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] %v"s);
	}

	// Guards the INI file. The game's input reads it, and the MCM's script, which
	// runs on another thread, reads and writes it.
	std::mutex g_iniLock;

	std::string IniPath()
	{
		return std::format("Data/SKSE/Plugins/{}.ini", Plugin::NAME);
	}

	std::optional<std::string> ReadIni()
	{
		std::ifstream file(IniPath(), std::ios::binary);
		if (!file) {
			return std::nullopt;
		}
		return std::string(std::istreambuf_iterator<char>(file), {});
	}

	// Writes in place rather than through a temporary file, so that mod managers
	// keep the file where the player has it.
	bool WriteIni(const std::string& a_text)
	{
		std::ofstream file(IniPath(), std::ios::binary | std::ios::trunc);
		file << a_text;
		file.close();
		if (!file) {
			SKSE::log::error("Couldn't write {}", IniPath());
			return false;
		}
		return true;
	}

	// Creates the INI if there isn't one, and adds any settings it doesn't have.
	void PrepareIni()
	{
		std::lock_guard lock(g_iniLock);
		const auto      text = ReadIni();
		if (!text || text->find_first_not_of(" \t\r\n") == std::string::npos) {
			std::error_code error;
			if (!text && std::filesystem::exists(IniPath(), error)) {
				SKSE::log::error("Couldn't read {}, so it was left alone", IniPath());
			} else if (WriteIni(Settings::DefaultText())) {
				SKSE::log::info("Created {}", IniPath());
			}
		} else if (!Settings::CanEdit(*text)) {
			SKSE::log::warn("The INI isn't plain text. Save it as ANSI or UTF-8, or delete it to get a new one");
		} else if (const auto full = Settings::Complete(*text); full != *text) {
			if (WriteIni(full)) {
				SKSE::log::info("Added the settings that were missing from the INI");
			}
		}
	}

	void LoadSettings()
	{
		Settings                 loaded;
		std::vector<std::string> warnings;
		bool                     found = false;
		{
			std::lock_guard lock(g_iniLock);
			if (const auto text = ReadIni()) {
				found = true;
				loaded = Settings::Parse(*text, [&](const std::string& a_text) { warnings.push_back(a_text); });
			}
		}

		// This runs every time a menu opens, so only report what's new.
		static bool                     first = true;
		static std::vector<std::string> lastWarnings;
		if (first || loaded != g_settings || warnings != lastWarnings) {
			SKSE::log::info("Settings {}", !found ? "file not found, using defaults" : (first ? "loaded" : "reloaded"));
			for (auto& warning : warnings) {
				SKSE::log::warn("{}", warning);
			}
			const auto& s = loaded;
			SKSE::log::info("  features: scroll={} blockSort={} mainPane={} offPane={} quantity={} swapSticks={}",
				s.mainHandScroll, s.blockSortOnUp, s.mainHandSwitchesPane, s.offHandStaysInPane, s.quantitySteps, s.swapSticks);
			SKSE::log::info("  scroll: gentle={} full={} deadzone={}; quantity: off={}/{} main={}/{}",
				s.scrollSpeedGentle, s.scrollSpeedFull, s.deadzone,
				s.offHandLeftRight, s.offHandUpDown, s.mainHandLeftRight, s.mainHandUpDown);
			SKSE::log::info("  acceleration: scroll={} quantity={} delay={} multiplier={}",
				s.accelerateScrolling, s.accelerateQuantity, s.accelerationDelay, s.accelerationMultiplier);
		}
		first = false;
		lastWarnings = std::move(warnings);
		g_settings = loaded;
		spdlog::set_level(g_settings.detailedLog ? spdlog::level::debug : spdlog::level::info);
	}

	void ReloadIfNeeded()
	{
		if (g_reloadSettings.exchange(false)) {
			LoadSettings();
		}
	}

	bool IsTrackedMenu(std::string_view a_name)
	{
		for (auto menu : TRACKED_MENUS) {
			if (menu == a_name) {
				return true;
			}
		}
		return false;
	}

	// ---- Flash movie inspection -------------------------------------------

	std::string Describe(const RE::GFxValue& a_value)
	{
		using Type = RE::GFxValue::ValueType;
		switch (a_value.GetType()) {
		case Type::kUndefined:
			return "undefined";
		case Type::kNull:
			return "null";
		case Type::kBoolean:
			return a_value.GetBool() ? "true" : "false";
		case Type::kNumber:
			return std::format("{}", a_value.GetNumber());
		case Type::kString:
			return std::format("\"{}\"", a_value.GetString() ? a_value.GetString() : "");
		case Type::kStringW:
			return "(wide string)";
		case Type::kObject:
			return "{object}";
		case Type::kArray:
			return std::format("[array, {} items]", a_value.GetArraySize());
		case Type::kDisplayObject:
			return "<clip>";
		default:
			return "?";
		}
	}

	bool IsContainer(const RE::GFxValue& a_value)
	{
		return a_value.IsDisplayObject() || a_value.IsObject();
	}

	// Members that point back up the tree or into globals; following them
	// would loop forever or dump half the game.
	bool IsSkippedMember(std::string_view a_name)
	{
		return a_name.starts_with("_parent") || a_name == "_root" || a_name == "_global" ||
		       a_name.starts_with("_level") || a_name == "__proto__" || a_name == "constructor" ||
		       a_name == "__constructor__" || a_name == "prototype" || a_name == "_listeners" ||
		       a_name == "entryList" || a_name == "_entryList";
	}

	struct DumpContext
	{
		int                      nodes{ 0 };
		std::vector<std::string> listCandidates;
	};

	void DumpValue(const RE::GFxValue& a_value, const std::string& a_path, int a_depth, DumpContext& a_ctx)
	{
		if (a_depth > MAX_DUMP_DEPTH || a_ctx.nodes >= MAX_DUMP_NODES) {
			return;
		}

		// Collect the members first, then recurse, so we never re-enter
		// Scaleform from inside its own visitor callback.
		std::vector<std::pair<std::string, RE::GFxValue>> members;
		a_value.VisitMembers([&](const char* a_name, const RE::GFxValue& a_member) {
			members.emplace_back(a_name ? a_name : "", a_member);
		});

		bool hasScroll = false;
		bool hasSelected = false;
		for (auto& [name, member] : members) {
			if (name == "_scrollPosition") {
				hasScroll = true;
			} else if (name == "_selectedIndex") {
				hasSelected = true;
			}
		}
		if (hasScroll && hasSelected) {
			a_ctx.listCandidates.push_back(a_path);
		}

		const std::string indent(static_cast<std::size_t>(a_depth) * 2, ' ');
		for (auto& [name, member] : members) {
			if (++a_ctx.nodes >= MAX_DUMP_NODES) {
				SKSE::log::info("{}... node limit reached", indent);
				return;
			}
			if (member.GetType() == RE::GFxValue::ValueType::kUndefined) {
				continue;  // methods and unset fields; just noise
			}

			const auto childPath = a_path + "." + name;
			SKSE::log::info("{}{} = {}", indent, name, Describe(member));

			if (IsContainer(member) && !IsSkippedMember(name)) {
				DumpValue(member, childPath, a_depth + 1, a_ctx);
			}
		}
	}

	// Only used when the item list isn't at any known path.
	void DumpMovie(const std::string& a_menuName, RE::GFxMovieView& a_movie)
	{
		RE::GFxValue root;
		if (!a_movie.GetVariable(&root, "_root")) {
			SKSE::log::info("Dump of {}: could not read _root", a_menuName);
			return;
		}

		SKSE::log::info("===== Movie dump: {} =====", a_menuName);
		DumpContext ctx;
		DumpValue(root, "_root", 0, ctx);
		SKSE::log::info("===== End of dump ({} nodes) =====", ctx.nodes);
		for (auto& path : ctx.listCandidates) {
			SKSE::log::info("List candidate in {}: {}", a_menuName, path);
		}
	}

	// ---- item list ----------------------------------------------------------

	// The parts of the open menu that the sticks act on.
	struct OpenList
	{
		RE::GPtr<RE::GFxMovieView> movie;
		RE::GFxValue               list;   // the item list
		RE::GFxValue               panel;  // InventoryLists: holds the item and category lists
		std::string                root;   // path of the menu itself, e.g. "_root.Menu_mc"
	};

	// Finds the menu's SkyUI item list. The first path is confirmed in game for
	// the inventory, magic and container menus; the rest are for crafting.
	bool FindList(const std::string& a_menuName, OpenList& a_open)
	{
		constexpr std::array PATHS{
			"_root.Menu_mc.inventoryLists.itemList",
			"_root.Menu_mc.CategoryList.itemList",
			"_root.Menu_mc.InventoryLists.itemList",
			"_root.Menu.inventoryLists.itemList",
			"_root.Menu.CategoryList.itemList",
			"_root.Menu.InventoryLists.itemList",
		};

		for (auto path : PATHS) {
			RE::GFxValue candidate;
			RE::GFxValue scroll;
			if (a_open.movie->GetVariable(&candidate, path) && IsContainer(candidate) &&
				candidate.GetMember("_scrollPosition", &scroll) && scroll.IsNumber()) {
				std::lock_guard lock(g_lock);
				if (auto& known = g_listPaths[a_menuName]; known != path) {
					known = path;
					SKSE::log::info("Item list in {}: {}", a_menuName, path);
				}
				a_open.list = candidate;

				const std::string full(path);
				const auto        panelPath = full.substr(0, full.rfind('.'));
				a_open.root = panelPath.substr(0, panelPath.rfind('.'));
				a_open.movie->GetVariable(&a_open.panel, panelPath.c_str());
				return true;
			}
		}
		return false;
	}

	// What SkyUI's list looks like right now. NONE means "could not be read".
	struct ListState
	{
		static constexpr int NONE = -999;

		int  selected{ NONE };      // entry index, -1 = nothing selected
		int  row{ NONE };           // position in the visible list, 0 = first
		int  rows{ NONE };          // number of rows after filtering
		int  visible{ NONE };       // number of rows on screen
		int  scroll{ NONE };
		int  maxScroll{ NONE };
		int  sortColumn{ NONE };
		int  sortState{ NONE };     // direction / variant of the active column
		int  sortPending{ NONE };   // Up presses SkyUI is about to act on
		bool inputDisabled{ false };

		bool operator==(const ListState&) const = default;

		// The same test SkyUI VR uses in TabularList.handleInput to turn Up into
		// a sort change.
		[[nodiscard]] bool AtTop() const { return selected == -1 || (selected >= 0 && row == 0); }

		[[nodiscard]] std::string ToString() const
		{
			auto text = [](int a_value) { return a_value == NONE ? "?"s : std::to_string(a_value); };
			return std::format("selected={} row={}/{} scroll={}/{} sortColumn={} sortState={} sortPending={}{}",
				text(selected), text(row), text(rows), text(scroll), text(maxScroll),
				text(sortColumn), text(sortState), text(sortPending), inputDisabled ? " inputDisabled" : "");
		}
	};

	int ReadInt(const RE::GFxValue& a_object, const char* a_member)
	{
		RE::GFxValue value;
		return a_object.GetMember(a_member, &value) && value.IsNumber() ? static_cast<int>(value.GetNumber()) : ListState::NONE;
	}

	int CallInt(RE::GFxValue& a_object, const char* a_method)
	{
		RE::GFxValue value;
		return a_object.Invoke(a_method, &value) && value.IsNumber() ? static_cast<int>(value.GetNumber()) : ListState::NONE;
	}

	ListState ReadList(RE::GFxValue& a_list)
	{
		ListState state;
		state.selected = ReadInt(a_list, "_selectedIndex");
		state.row = state.selected == -1 ? -1 : CallInt(a_list, "getSelectedListEnumIndex");
		state.rows = CallInt(a_list, "getListEnumSize");
		state.visible = ReadInt(a_list, "_listIndex");
		state.scroll = ReadInt(a_list, "_scrollPosition");
		state.maxScroll = ReadInt(a_list, "_maxScrollPosition");
		state.sortPending = ReadInt(a_list, "_columnOpRequested");

		RE::GFxValue disabled;
		state.inputDisabled = a_list.GetMember("disableInput", &disabled) && disabled.IsBool() && disabled.GetBool();

		RE::GFxValue layout;
		if (a_list.GetMember("_layout", &layout) && IsContainer(layout)) {
			state.sortColumn = ReadInt(layout, "_activeColumnIndex");
			state.sortState = ReadInt(layout, "_activeColumnState");
		}
		return state;
	}

	// Reads the open menu's list and, unless a_log is false, logs it if anything
	// changed since last time.
	// Returns false if no tracked menu is open or its list can't be read.
	bool CheckList(ListState& a_state, OpenList& a_open, bool a_log = true)
	{
		static std::string lastMenu;
		static ListState   last;
		static std::string dumpedMenu;

		std::string menu;
		{
			std::lock_guard lock(g_lock);
			menu = g_openMenu;
		}
		if (menu.empty()) {
			lastMenu.clear();
			return false;
		}

		auto ui = RE::UI::GetSingleton();
		a_open.movie = ui ? ui->GetMovieView(menu) : nullptr;
		if (!a_open.movie) {
			return false;
		}

		if (!FindList(menu, a_open)) {
			if (dumpedMenu != menu) {
				dumpedMenu = menu;
				SKSE::log::warn("No SkyUI item list found in {}, so the sticks work as usual there", menu);
				if (g_settings.detailedLog) {
					DumpMovie(menu, *a_open.movie);
				}
			}
			return false;
		}

		a_state = ReadList(a_open.list);
		if (a_log && (menu != lastMenu || a_state != last)) {
			SKSE::log::debug("  list: {}", a_state.ToString());
			lastMenu = menu;
			last = a_state;
		}
		return true;
	}

	// ---- main-hand scrolling --------------------------------------------------

	// Turns a held stick into scroll steps. One gesture lasts from pushing the
	// stick up or down until it is centred again.
	class Scroller
	{
	public:
		[[nodiscard]] bool IsActive() const { return _active; }

		// Whether this stick position starts a scroll. Left and right don't, so
		// they still switch categories.
		static bool Starts(float a_x, float a_y)
		{
			return std::abs(a_y) > g_settings.deadzone && std::abs(a_y) >= std::abs(a_x);
		}

		// Forget a gesture whose end was never seen (e.g. the menu closed).
		void DropIfStale()
		{
			if (_active && Seconds(Clock::now() - _lastTime) > 0.25f) {
				_active = false;
			}
		}

		void Begin(const ListState& a_state)
		{
			_active = true;
			_direction = 0;
			_startScroll = a_state.scroll;
			_lastTime = Clock::now();
		}

		void End(const ListState& a_state)
		{
			_active = false;
			SKSE::log::debug("Main-hand scroll: {} -> {} of {}", _startScroll, a_state.scroll, a_state.maxScroll);
		}

		void Update(RE::GFxValue& a_list, const ListState& a_state, float a_y, float a_multiplier)
		{
			const auto  now = Clock::now();
			const float elapsed = (std::min)(Seconds(now - _lastTime), 0.1f);
			_lastTime = now;

			const float push = std::clamp((std::abs(a_y) - g_settings.deadzone) / (1.0f - g_settings.deadzone), 0.0f, 1.0f);
			if (push <= 0.0f) {
				return;
			}

			const int direction = a_y > 0.0f ? -1 : 1;  // stick up = towards the first row
			if (direction != _direction) {
				_direction = direction;
				_rows = 1.0f;  // a quick flick always moves one row
			} else {
				// The cube keeps gentle pushes slow and reaches full speed at full tilt.
				const float gentle = g_settings.scrollSpeedGentle;
				const float full = g_settings.scrollSpeedFull;
				const float speed = gentle * push + (full - gentle) * push * push * push;
				_rows += elapsed * speed * a_multiplier;
			}

			const int steps = static_cast<int>(_rows);
			if (steps == 0) {
				return;
			}
			_rows -= static_cast<float>(steps);

			if (a_state.scroll < 0 || a_state.maxScroll <= 0) {
				return;  // unreadable, or everything already fits on screen
			}
			const int target = std::clamp(a_state.scroll + direction * steps, 0, a_state.maxScroll);
			if (target != a_state.scroll) {
				ScrollTo(a_list, target);
			}
		}

	private:
		using Clock = std::chrono::steady_clock;

		static float Seconds(Clock::duration a_time) { return std::chrono::duration<float>(a_time).count(); }

		static void ScrollTo(RE::GFxValue& a_list, int a_target)
		{
			// SkyUI's own property: moves the scrollbar, which updates the list.
			a_list.SetMember("scrollPosition", RE::GFxValue(static_cast<double>(a_target)));

			if (ReadInt(a_list, "_scrollPosition") != a_target) {
				static bool logged = false;
				if (!logged) {
					logged = true;
					SKSE::log::info("scrollPosition didn't apply at once; calling updateScrollPosition");
				}
				const std::array args{ RE::GFxValue(static_cast<double>(a_target)) };
				a_list.Invoke("updateScrollPosition", args);
			}

			const auto state = ReadList(a_list);
			if (state.selected < 0 || state.row < 0 || state.visible <= 0) {
				return;
			}

			const int clip = state.row - state.scroll;
			if (clip < 0 || clip >= state.visible) {
				// The selected item went off screen. Deselect it, as SkyUI does when
				// paging, so a button press can't use or drop an item you can't see.
				const std::array args{ RE::GFxValue(-1.0), RE::GFxValue(0.0) };  // nothing, SELECT_MOUSE
				a_list.Invoke("doSetSelectedIndex", args);
			} else {
				// SkyUI restores the selection by screen row when the list is rebuilt
				// (after using an item, say), so tell it which row that is now.
				a_list.SetMember("_curClipIndex", RE::GFxValue(static_cast<double>(clip)));
			}
		}

		bool              _active{ false };
		int               _direction{ 0 };
		int               _startScroll{ 0 };
		float             _rows{ 0.0f };
		Clock::time_point _lastTime{};
	};

	// ---- stick handling -------------------------------------------------------

	// DirectionHandler turns stick movement into the Up/Down/Left/Right that
	// menus receive, including the repeats while the stick is held. To keep a
	// movement from the menu, hand it a centred stick instead: it then sends
	// nothing, and doesn't stay stuck on the previous direction either.
	struct ThumbstickHook
	{
		using Clock = std::chrono::steady_clock;

		// One push of a stick, from leaving the centre until it returns.
		struct Push
		{
			bool              deflected{ false };
			bool              began{ false };    // true only on the event that starts the push
			bool              allowed{ false };  // started while the list accepted input
			bool              used{ false };     // already did its job; ignore until centred
			bool              vertical{ false };  // started as up/down rather than left/right
			Clock::time_point last{};
			Clock::time_point fullSince{};  // when the stick reached full tilt
			bool              full{ false };

			// How much faster to go, given how long the stick has been at full tilt.
			[[nodiscard]] float Acceleration(bool a_enabled) const
			{
				const bool ready = full && std::chrono::duration<float>(last - fullSince).count() >= g_settings.accelerationDelay;
				return a_enabled && ready ? g_settings.accelerationMultiplier : 1.0f;
			}

			void Update(float a_x, float a_y, bool a_inputDisabled)
			{
				const auto now = Clock::now();
				if (now - last > 250ms) {
					*this = {};  // the end of the last push was never seen
				}
				last = now;

				const bool out = (std::max)(std::abs(a_x), std::abs(a_y)) > g_settings.deadzone;
				began = out && !deflected;
				if (began) {
					allowed = !a_inputDisabled;
					vertical = std::abs(a_y) >= std::abs(a_x);
				} else if (!out) {
					used = false;
				}
				deflected = out;

				const bool nowFull = std::hypot(a_x, a_y) >= FULL_TILT;
				if (nowFull && !full) {
					fullSince = now;
				}
				full = nowFull;
			}
		};

		static bool thunk(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event)
		{
			static Scroller scroller;
			static Push     mainPush;
			static Push     offPush;

			if (!a_event) {
				return func(a_this, a_event);
			}

			ReloadIfNeeded();

			const bool mainHand = IsMainHand(*a_event);
			if (mainHand) {
				scroller.DropIfStale();
			}

			ListState state;
			OpenList  open;
			if (!CheckList(state, open, !scroller.IsActive())) {
				return func(a_this, a_event);
			}

			const float x = a_event->xValue;
			const float y = a_event->yValue;
			Push&       push = mainHand ? mainPush : offPush;
			push.Update(x, y, state.inputDisabled);

			bool block = false;
			if (state.inputDisabled) {
				// A box is open on top of the list, or the menu is opening or closing.
				if (scroller.IsActive() && mainHand) {
					scroller.End(state);
				}
				if (IsQuantityBoxOpen(open)) {
					return QuantityBox(a_this, a_event, push, open, mainHand);
				}
			} else if (push.used) {
				block = true;
			} else if (mainHand) {
				if (MainHand(scroller, push, state, open, x, y)) {
					return PassCentred(a_this, a_event);
				}
			} else {
				block = OffHand(push, state, open, x, y);
			}

			LogDecision(*a_event, block);
			return block ? PassCentred(a_this, a_event) : func(a_this, a_event);
		}

		// Returns true if the menu shouldn't see this movement.
		static bool MainHand(Scroller& a_scroller, Push& a_push, const ListState& a_state, OpenList& a_open, float a_x, float a_y)
		{
			const bool scrolls = g_settings.mainHandScroll;
			const bool switches = g_settings.mainHandSwitchesPane && HasTwoPanes(a_open);

			if (a_scroller.IsActive() && (!scrolls || (a_x == 0.0f && a_y == 0.0f))) {
				a_scroller.End(a_state);
			} else if (scrolls && !a_scroller.IsActive() && Scroller::Starts(a_x, a_y)) {
				a_scroller.Begin(a_state);
			}
			if (a_scroller.IsActive()) {
				a_scroller.Update(a_open.list, a_state, a_y, a_push.Acceleration(g_settings.accelerateScrolling));
				return true;
			}

			// The game reacts to very small movements, so without this the selection
			// or category could change just before a scroll or pane switch starts.
			if (!a_push.deflected && (scrolls || switches)) {
				return true;
			}

			if (std::abs(a_y) >= std::abs(a_x)) {
				return Up(a_push, a_state, a_open, a_x, a_y);  // only reached with scrolling off
			}

			// Left or right. With a single pane there is nothing to switch to, so
			// the stick switches categories as usual.
			if (!switches) {
				return false;
			}
			if (a_push.vertical) {
				return true;  // an up/down push that drifted sideways
			}
			if (a_push.allowed) {
				const bool ok = a_open.panel.Invoke("toggleTab");
				if (ok) {
					SKSE::log::debug("Main-hand {}: switch pane", a_x < 0.0f ? "left" : "right");
				} else {
					SKSE::log::error("Couldn't switch panes: toggleTab failed");
				}
			}
			a_push.used = true;  // one switch per push
			return true;
		}

		// Whether SkyUI would turn this movement into a sort change we don't want.
		static bool WouldSort(const ListState& a_state, float a_x, float a_y)
		{
			return g_settings.blockSortOnUp && a_y > 0.0f && a_y >= std::abs(a_x) && a_state.AtTop();
		}

		// Handles Up for a stick that moves the selection. Also gets Down, which it
		// leaves to the menu. Returns true if the menu shouldn't see this movement.
		static bool Up(Push& a_push, const ListState& a_state, OpenList& a_open, float a_x, float a_y)
		{
			if (a_y <= 0.0f) {
				return false;
			}

			// With nothing selected, Up picks an item instead of sorting: the first one
			// at the top of the list, or the last one on screen further down. (Further
			// down, that applies even if sorting on Up is allowed.)
			const bool atTop = a_state.scroll <= 0;
			if (a_state.selected == -1 && a_push.deflected && (g_settings.blockSortOnUp || !atTop)) {
				const std::array args{ RE::GFxValue(atTop) };
				a_open.list.Invoke("selectDefaultIndex", args);
				a_push.used = true;  // don't move again until the next push
				return true;
			}
			return WouldSort(a_state, a_x, a_y);
		}

		// Returns true if the menu shouldn't see this movement.
		static bool OffHand(Push& a_push, const ListState& a_state, OpenList& a_open, float a_x, float a_y)
		{
			if (a_y > 0.0f && a_y >= std::abs(a_x)) {
				return Up(a_push, a_state, a_open, a_x, a_y);
			}

			// SkyUI VR switches panes on Left at the first category. Wrap around to
			// the last category instead, as Right already does at the other end.
			if (g_settings.offHandStaysInPane && a_x < 0.0f && -a_x > std::abs(a_y) &&
				HasTwoPanes(a_open) && AtFirstCategory(a_open)) {
				// Only a new push wraps. Holding Left stops at the first category.
				if (a_push.began && a_push.allowed) {
					RE::GFxValue categories;
					const bool   ok = a_open.panel.GetMember("categoryList", &categories) &&
					                categories.Invoke("moveSelectionLeft");
					if (ok) {
						SKSE::log::debug("Off-hand left at first category: wrap to last");
					} else {
						SKSE::log::error("Couldn't wrap categories: moveSelectionLeft failed");
					}
					a_push.used = true;
				}
				return true;
			}
			return false;
		}

		static bool HasTwoPanes(const OpenList& a_open)
		{
			RE::GFxValue tabbed;
			return IsContainer(a_open.panel) && a_open.panel.GetMember("_bTabbed", &tabbed) && tabbed.IsBool() && tabbed.GetBool();
		}

		// The same test SkyUI VR uses before switching panes.
		static bool AtFirstCategory(const OpenList& a_open)
		{
			RE::GFxValue categories;
			RE::GFxValue first;
			return a_open.panel.GetMember("categoryList", &categories) &&
			       categories.Invoke("selectionAtBeginningOfSegment", &first) && first.IsBool() && first.GetBool();
		}

		static std::string QuantitySliderPath(const OpenList& a_open)
		{
			return a_open.root + ".itemCard.QuantitySlider_mc";
		}

		// SkyUI hides the bar (alpha 0) whenever the quantity box isn't showing.
		// Message boxes and other lists must keep their normal up and down.
		static bool IsQuantityBoxOpen(const OpenList& a_open)
		{
			RE::GFxValue alpha;
			return a_open.movie->GetVariable(&alpha, (QuantitySliderPath(a_open) + "._alpha").c_str()) &&
			       alpha.IsNumber() && alpha.GetNumber() > 0.0;
		}

		// The bar only knows left and right, so up is sent as right (more) and down
		// as left (less). The game still handles the repeats while held.
		static bool QuantityBox(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event, const Push& a_push, OpenList& a_open, bool a_mainHand)
		{
			if (!g_settings.quantitySteps) {
				SetQuantityStep(a_open, 1.0);  // undo ours, if it was just turned off
				return func(a_this, a_event);
			}

			// Wait until the direction is clear. It then stays the same for the whole
			// push, so a slightly diagonal push can't jump between step sizes. A push
			// that began before the box opened (while scrolling, say) doesn't count.
			if (!a_push.deflected || a_push.allowed) {
				return PassCentred(a_this, a_event);
			}

			const auto& s = g_settings;
			const int   items = a_push.vertical ? (a_mainHand ? s.mainHandUpDown : s.offHandUpDown) :
			                                      (a_mainHand ? s.mainHandLeftRight : s.offHandLeftRight);
			const float multiplier = a_push.Acceleration(s.accelerateQuantity);
			SetQuantityStep(a_open, std::round(static_cast<double>(items) * multiplier));
			return PassAs(a_this, a_event, a_push.vertical ? a_event->yValue : a_event->xValue, 0.0f);
		}

		// The bar moves by its _snapInterval on every step.
		static void SetQuantityStep(OpenList& a_open, double a_items)
		{
			constexpr auto BASE = "uviBaseSnapInterval";  // our own note on the slider

			RE::GFxValue slider;
			RE::GFxValue current;
			const auto   path = QuantitySliderPath(a_open);
			if (!a_open.movie->GetVariable(&slider, path.c_str()) || !IsContainer(slider) ||
				!slider.GetMember("_snapInterval", &current) || !current.IsNumber()) {
				return;
			}

			RE::GFxValue base;
			if (!slider.GetMember(BASE, &base) || !base.IsNumber()) {
				base = current;
				slider.SetMember(BASE, base);
			}

			const double step = base.GetNumber() * a_items;
			if (current.GetNumber() == step) {
				return;
			}
			slider.SetMember("_snapInterval", RE::GFxValue(step));

			// With snapping on, the bar rounds to whole steps and could go past the
			// stack size. Amounts are whole numbers without it anyway.
			RE::GFxValue snapping;
			const bool   snaps = slider.GetMember("_snapping", &snapping) && snapping.IsBool() && snapping.GetBool();
			if (snaps) {
				slider.SetMember("_snapping", RE::GFxValue(false));
			}
			SKSE::log::debug("Quantity step: {}{}", step, snaps ? " (snapping turned off)" : "");
		}

		// Whether this stick does the main-hand jobs. VR controllers come in pairs
		// from device 3 up: odd = main hand. The game swaps them itself in left-handed
		// mode; SwapSticks reverses whichever way round that is.
		static bool IsMainHand(const RE::ThumbstickEvent& a_event)
		{
			const int  device = static_cast<int>(a_event.device.get());
			const bool main = device >= 3 && device <= 12 && device % 2 == 1;
			return main != g_settings.swapSticks;
		}

		static bool PassCentred(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event)
		{
			return PassAs(a_this, a_event, 0.0f, 0.0f);
		}

		// Lets the game handle the event as if the stick were somewhere else.
		static bool PassAs(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event, float a_x, float a_y)
		{
			const float x = a_event->xValue;
			const float y = a_event->yValue;
			a_event->xValue = a_x;
			a_event->yValue = a_y;
			const bool result = func(a_this, a_event);
			a_event->xValue = x;
			a_event->yValue = y;
			return result;
		}

		// One line per change, not per frame.
		static void LogDecision(const RE::ThumbstickEvent& a_event, bool a_block)
		{
			const float x = a_event.xValue;
			const float y = a_event.yValue;
			const char* what = "centred";
			if (a_block) {
				what = "BLOCKED";
			} else if (y > 0.0f && y >= std::abs(x)) {
				what = "Up passed";
			} else if (y < 0.0f && -y >= std::abs(x)) {
				what = "Down passed";
			} else if (x != 0.0f) {
				what = x < 0.0f ? "Left passed" : "Right passed";
			}

			static std::unordered_map<std::uint32_t, std::string_view> last;
			auto& previous = last[a_event.GetIDCode()];
			if (previous != what) {
				previous = what;
				SKSE::log::debug("{} stick (dev={}): {} x={:.2f} y={:.2f}",
					a_event.GetIDCode() == RE::ThumbstickEvent::InputType::kLeftThumbstick ? "Left" : "Right",
					static_cast<int>(a_event.device.get()), what, x, y);
			}
		}

		static inline REL::Relocation<decltype(thunk)> func;
	};

	void InstallThumbstickHook()
	{
		// MenuEventHandler::ProcessThumbstick is virtual function 6 in VR.
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_DirectionHandler[0] };
		ThumbstickHook::func = vtbl.write_vfunc(0x6, ThumbstickHook::thunk);
		SKSE::log::info("Thumbstick hook installed");
	}

	// ---- event sinks ------------------------------------------------------

	class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static MenuSink* GetSingleton()
		{
			static MenuSink singleton;
			return &singleton;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (!a_event) {
				return RE::BSEventNotifyControl::kContinue;
			}

			const std::string name(a_event->menuName.c_str());
			if (!IsTrackedMenu(name)) {
				return RE::BSEventNotifyControl::kContinue;
			}

			SKSE::log::debug("---- {} {} ----", name, a_event->opening ? "opened" : "closed");

			std::lock_guard lock(g_lock);
			if (a_event->opening) {
				g_openMenu = name;
				g_reloadSettings = true;
			} else if (g_openMenu == name) {
				g_openMenu.clear();
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	class InputSink final : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static InputSink* GetSingleton()
		{
			static InputSink singleton;
			return &singleton;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			if (!a_event) {
				return RE::BSEventNotifyControl::kContinue;
			}

			ReloadIfNeeded();
			if (!g_settings.detailedLog) {
				return RE::BSEventNotifyControl::kContinue;  // this sink only logs
			}

			std::string menu;
			{
				std::lock_guard lock(g_lock);
				menu = g_openMenu;
			}
			if (menu.empty()) {
				return RE::BSEventNotifyControl::kContinue;
			}

			for (auto event = *a_event; event; event = event->next) {
				LogEvent(*event);
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		// VR controllers come in pairs from device 3 up: primary (main hand,
		// odd numbers) then secondary (off hand, even). Learned in HMD HUD.
		static const char* HandName(int a_device)
		{
			if (a_device < 3 || a_device > 12) {
				return "non-VR";
			}
			return a_device % 2 == 1 ? "MAIN" : "OFF";
		}

		void LogEvent(RE::InputEvent& a_event)
		{
			const auto type = a_event.GetEventType();
			const auto device = static_cast<int>(a_event.GetDevice());

			switch (type) {
			case RE::INPUT_EVENT_TYPE::kButton:
				{
					auto button = a_event.AsButtonEvent();
					if (!button) {
						break;
					}
					// Log presses and releases, but only the first and every
					// tenth repeat while held, to show the repeat rate.
					const bool down = button->IsDown();
					const bool up = button->IsUp();
					if (!down && !up) {
						if (++_heldRepeats % 10 != 0) {
							break;
						}
					} else {
						_heldRepeats = 0;
					}

					const char* userEvent = button->QUserEvent().c_str();
					SKSE::log::debug("Button  {} dev={} id={} userEvent=\"{}\" value={:.2f} held={:.2f}s {}",
						HandName(device), device, button->GetIDCode(), userEvent ? userEvent : "",
						button->Value(), button->HeldDuration(),
						down ? "DOWN" : (up ? "UP" : "(held)"));

					if (down) {
						// Direct call, not a UI task: CheckList keeps state, so
						// it must stay on the input thread like the stick hook.
						ListState state;
						OpenList  open;
						CheckList(state, open);
					}
					break;
				}

			case RE::INPUT_EVENT_TYPE::kThumbstick:
				break;  // logged by ThumbstickHook

			case RE::INPUT_EVENT_TYPE::kMouseMove:
				// Mouse Fix / OpenComposite pointer. Count only, to keep the log readable.
				if (++_mouseMoves % 200 == 1) {
					SKSE::log::debug("MouseMove (seen {} so far)", _mouseMoves);
				}
				break;

			default:
				{
					const char* userEvent = a_event.QUserEvent().c_str();
					SKSE::log::debug("Other   type={} dev={} userEvent=\"{}\"",
						static_cast<int>(type), device, userEvent ? userEvent : "");
					break;
				}
			}
		}

		std::uint32_t                                 _heldRepeats{ 0 };
		std::uint32_t                                 _mouseMoves{ 0 };
	};

	// ---- SKSE lifecycle ---------------------------------------------------

	// Papyrus functions for the optional MCM (UviSkyUIVRControlsMCM.psc). They only
	// touch the INI file. The menus pick up changes the next time one opens.
	namespace Mcm
	{
		constexpr auto SCRIPT = "UviSkyUIVRControlsMCM"sv;

		std::optional<Settings::Value> Find(const RE::BSFixedString& a_name)
		{
			std::lock_guard lock(g_iniLock);
			Settings        settings;
			if (const auto text = ReadIni()) {
				settings = Settings::Parse(*text, [](const std::string&) {});
			}
			return settings.Find(a_name.c_str() ? a_name.c_str() : "");
		}

		bool IsPluginLoaded(RE::StaticFunctionTag*)
		{
			return true;
		}

		float GetSetting(RE::StaticFunctionTag*, RE::BSFixedString a_name)
		{
			const auto value = Find(a_name);
			return value ? value->current : 0.0f;
		}

		float GetDefault(RE::StaticFunctionTag*, RE::BSFixedString a_name)
		{
			const auto value = Find(a_name);
			return value ? value->standard : 0.0f;
		}

		// Returns whether it was saved.
		bool SetSetting(RE::StaticFunctionTag*, RE::BSFixedString a_name, float a_value)
		{
			const std::string name = a_name.c_str() ? a_name.c_str() : "";
			std::lock_guard   lock(g_iniLock);
			const auto        old = ReadIni();
			std::error_code   error;
			if (!old && std::filesystem::exists(IniPath(), error)) {
				SKSE::log::error("Couldn't read {}, so {} wasn't changed", IniPath(), name);
				return false;
			}
			const auto        text = Settings::Change(old.value_or(""), name, a_value);
			if (!text) {
				SKSE::log::error("The MCM couldn't change {}", name);
				return false;
			}
			if (old && *old == *text) {
				return true;
			}
			if (!WriteIni(*text)) {
				return false;
			}
			SKSE::log::info("MCM: {} = {}", name, a_value);
			g_reloadSettings = true;
			return true;
		}

		bool Register(RE::BSScript::IVirtualMachine* a_vm)
		{
			a_vm->RegisterFunction("IsPluginLoaded"sv, SCRIPT, IsPluginLoaded);
			a_vm->RegisterFunction("GetSetting"sv, SCRIPT, GetSetting);
			a_vm->RegisterFunction("GetDefault"sv, SCRIPT, GetDefault);
			a_vm->RegisterFunction("SetSetting"sv, SCRIPT, SetSetting);
			return true;
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			// Same point HMD HUD registers its input sink.
			if (auto input = RE::BSInputDeviceManager::GetSingleton()) {
				input->AddEventSink(InputSink::GetSingleton());
				SKSE::log::info("Input sink registered");
			} else {
				SKSE::log::error("BSInputDeviceManager not available");
			}
			if (auto ui = RE::UI::GetSingleton()) {
				ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuSink::GetSingleton());
				SKSE::log::info("Menu sink registered");
			} else {
				SKSE::log::error("UI not available");
			}
			break;
		default:
			break;
		}
	}
}

// SKSEVR uses the older plugin interface and refuses any DLL without a
// SKSEPlugin_Query export. CommonLib's template generates one, but whether that
// generated file gets compiled depends on the build order: a clean ClibDT build
// skips it, a rebuild can include it. So this is only a fallback: the linker
// uses it when no other SKSEPlugin_Query exists, and ignores it otherwise.
extern "C" bool SkyUIVRControl_QueryFallback(const SKSE::QueryInterface* a_skse, SKSE::PluginInfo* a_info)
{
	a_info->infoVersion = SKSE::PluginInfo::kVersion;
	a_info->name = Plugin::NAME.data();
	a_info->version = 1;

	return !a_skse->IsEditor();
}
#pragma comment(linker, "/alternatename:SKSEPlugin_Query=SkyUIVRControl_QueryFallback")
#pragma comment(linker, "/export:SKSEPlugin_Query")

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	InitializeLog();
	SKSE::log::info("{} {} loaded"sv, Plugin::NAME, Plugin::VERSION);

	if (!REL::Module::IsVR()) {
		SKSE::log::info("Not running Skyrim VR; doing nothing");
		return true;
	}

	PrepareIni();
	LoadSettings();
	InstallThumbstickHook();
	if (auto* papyrus = SKSE::GetPapyrusInterface()) {
		papyrus->Register(Mcm::Register);
	}
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
