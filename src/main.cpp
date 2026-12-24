// SkyUI_VR-Control_Edit_Uvi
//
// In SkyUI's item menus:
//   - the main-hand stick scrolls the list instead of moving the selection;
//   - Up at the top of the list no longer changes the sorting.
// The off-hand stick still moves the selection one item at a time.
//
// Log: Documents\My Games\Skyrim VR\SKSE\SkyUI_VR-Control_Edit_Uvi.log

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <mutex>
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

	// Main-hand scrolling. For comparison, holding a stick in SkyUI moves the
	// selection about 9.5 rows per second.
	constexpr float SCROLL_DEADZONE = 0.25f;    // stick movement below this is ignored
	constexpr float SCROLL_SPEED_START = 20.0f;  // rows per second, stick fully pushed
	constexpr float SCROLL_SPEED_MAX = 80.0f;    // rows per second after holding it
	constexpr float SCROLL_RAMP_SECONDS = 2.0f;  // time to go from start to max speed

	// Limits for the movie dump, so a big inventory can't flood the log.
	constexpr int MAX_DUMP_DEPTH = 6;
	constexpr int MAX_DUMP_NODES = 4000;

	// Shared state. Menu events and input events can arrive on different
	// threads, so everything here is guarded by one mutex.
	std::mutex                                   g_lock;
	std::string                                  g_openMenu;     // tracked menu currently open, or empty
	std::unordered_map<std::string, std::string> g_listPaths;    // menu name -> path of its item list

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

	// Finds the menu's SkyUI item list. The first path is confirmed in game for
	// the inventory, magic and container menus; the rest are for crafting.
	bool FindList(const std::string& a_menuName, RE::GFxMovieView& a_movie, RE::GFxValue& a_list)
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
			if (a_movie.GetVariable(&candidate, path) && IsContainer(candidate) &&
				candidate.GetMember("_scrollPosition", &scroll) && scroll.IsNumber()) {
				std::lock_guard lock(g_lock);
				if (auto& known = g_listPaths[a_menuName]; known != path) {
					known = path;
					SKSE::log::info("Item list in {}: {}", a_menuName, path);
				}
				a_list = candidate;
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
	bool CheckList(ListState& a_state, RE::GFxValue& a_list, bool a_log = true)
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
		auto movie = ui ? ui->GetMovieView(menu) : nullptr;
		if (!movie) {
			return false;
		}

		if (!FindList(menu, *movie, a_list)) {
			if (dumpedMenu != menu) {
				dumpedMenu = menu;
				SKSE::log::info("No item list found in {}", menu);
				DumpMovie(menu, *movie);
			}
			return false;
		}

		a_state = ReadList(a_list);
		if (a_log && (menu != lastMenu || a_state != last)) {
			SKSE::log::info("  list: {}", a_state.ToString());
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
			return std::abs(a_y) > SCROLL_DEADZONE && std::abs(a_y) >= std::abs(a_x);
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
			SKSE::log::info("Main-hand scroll: {} -> {} of {}", _startScroll, a_state.scroll, a_state.maxScroll);
		}

		void Update(RE::GFxValue& a_list, const ListState& a_state, float a_y)
		{
			const auto  now = Clock::now();
			const float elapsed = (std::min)(Seconds(now - _lastTime), 0.1f);
			_lastTime = now;

			const float push = std::clamp((std::abs(a_y) - SCROLL_DEADZONE) / (1.0f - SCROLL_DEADZONE), 0.0f, 1.0f);
			if (push <= 0.0f) {
				return;
			}

			const int direction = a_y > 0.0f ? -1 : 1;  // stick up = towards the first row
			if (direction != _direction) {
				_direction = direction;
				_held = 0.0f;
				_rows = 1.0f;  // a quick flick always moves one row
			} else {
				_held += elapsed;
				const float ramp = (std::min)(_held / SCROLL_RAMP_SECONDS, 1.0f);
				_rows += elapsed * push * std::lerp(SCROLL_SPEED_START, SCROLL_SPEED_MAX, ramp);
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
		float             _held{ 0.0f };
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
		static bool thunk(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event)
		{
			static Scroller scroller;
			static bool     upHandled = false;  // off hand: this push of Up is used up

			if (!a_event) {
				return func(a_this, a_event);
			}

			const bool mainHand = IsMainHand(*a_event);
			if (mainHand) {
				scroller.DropIfStale();
			}

			ListState    state;
			RE::GFxValue list;
			if (!CheckList(state, list, !scroller.IsActive())) {
				return func(a_this, a_event);
			}

			const float x = a_event->xValue;
			const float y = a_event->yValue;

			if (mainHand) {
				if (scroller.IsActive() && ((x == 0.0f && y == 0.0f) || state.inputDisabled)) {
					scroller.End(state);
				} else if (!scroller.IsActive() && !state.inputDisabled && Scroller::Starts(x, y)) {
					scroller.Begin(state);
				}

				if (scroller.IsActive()) {
					scroller.Update(list, state, y);
					return PassCentred(a_this, a_event);
				}

				// The game reacts to very small movements, so without this the
				// selection could move just before a scroll starts.
				if (!state.inputDisabled && (std::max)(std::abs(x), std::abs(y)) <= SCROLL_DEADZONE) {
					return PassCentred(a_this, a_event);
				}
			}

			const bool up = y > 0.0f && y >= std::abs(x);
			if (!mainHand && !up) {
				upHandled = false;
			}

			bool block = up && !state.inputDisabled && state.AtTop();
			if (!mainHand && up && !state.inputDisabled) {
				if (upHandled) {
					block = true;
				} else if (state.selected == -1 && state.scroll > 0) {
					// Nothing selected after scrolling: Up picks the last row on
					// screen, just as Down picks the first.
					const std::array args{ RE::GFxValue(false) };
					list.Invoke("selectDefaultIndex", args);
					upHandled = true;
				}
			}

			LogDecision(*a_event, up, block);
			return block ? PassCentred(a_this, a_event) : func(a_this, a_event);
		}

		// VR controllers come in pairs from device 3 up: odd = main hand.
		static bool IsMainHand(const RE::ThumbstickEvent& a_event)
		{
			const int device = static_cast<int>(a_event.device.get());
			return device >= 3 && device <= 12 && device % 2 == 1;
		}

		static bool PassCentred(RE::DirectionHandler* a_this, RE::ThumbstickEvent* a_event)
		{
			const float x = a_event->xValue;
			const float y = a_event->yValue;
			a_event->xValue = 0.0f;
			a_event->yValue = 0.0f;
			const bool result = func(a_this, a_event);
			a_event->xValue = x;
			a_event->yValue = y;
			return result;
		}

		// One line per change, not per frame.
		static void LogDecision(const RE::ThumbstickEvent& a_event, bool a_up, bool a_block)
		{
			const float x = a_event.xValue;
			const float y = a_event.yValue;
			const char* what = "centred";
			if (a_up) {
				what = a_block ? "Up BLOCKED" : "Up passed";
			} else if (y < 0.0f && -y >= std::abs(x)) {
				what = "Down passed";
			} else if (x != 0.0f) {
				what = x < 0.0f ? "Left passed" : "Right passed";
			}

			static std::unordered_map<std::uint32_t, std::string_view> last;
			auto& previous = last[a_event.GetIDCode()];
			if (previous != what) {
				previous = what;
				SKSE::log::info("{} stick (dev={}): {} x={:.2f} y={:.2f}",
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

			SKSE::log::info("---- {} {} ----", name, a_event->opening ? "opened" : "closed");

			std::lock_guard lock(g_lock);
			if (a_event->opening) {
				g_openMenu = name;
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
					SKSE::log::info("Button  {} dev={} id={} userEvent=\"{}\" value={:.2f} held={:.2f}s {}",
						HandName(device), device, button->GetIDCode(), userEvent ? userEvent : "",
						button->Value(), button->HeldDuration(),
						down ? "DOWN" : (up ? "UP" : "(held)"));

					if (down) {
						// Direct call, not a UI task: CheckList keeps state, so
						// it must stay on the input thread like the stick hook.
						ListState    state;
						RE::GFxValue list;
						CheckList(state, list);
					}
					break;
				}

			case RE::INPUT_EVENT_TYPE::kThumbstick:
				break;  // logged by ThumbstickHook

			case RE::INPUT_EVENT_TYPE::kMouseMove:
				// Mouse Fix / OpenComposite pointer. Count only, to keep the log readable.
				if (++_mouseMoves % 200 == 1) {
					SKSE::log::info("MouseMove (seen {} so far)", _mouseMoves);
				}
				break;

			default:
				{
					const char* userEvent = a_event.QUserEvent().c_str();
					SKSE::log::info("Other   type={} dev={} userEvent=\"{}\"",
						static_cast<int>(type), device, userEvent ? userEvent : "");
					break;
				}
			}
		}

		std::uint32_t                                 _heldRepeats{ 0 };
		std::uint32_t                                 _mouseMoves{ 0 };
	};

	// ---- SKSE lifecycle ---------------------------------------------------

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
	SKSE::log::info("{} {} loaded (phase 3: main-hand scrolling)"sv, Plugin::NAME, Plugin::VERSION);

	if (!REL::Module::IsVR()) {
		SKSE::log::info("Not running Skyrim VR; doing nothing");
		return true;
	}

	InstallThumbstickHook();
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
