#pragma once
// Settings from Data\SKSE\Plugins\SkyUI_VR-Control_Edit_Uvi.ini.
// The mod ships without that file, so updates can't overwrite it. The plugin
// writes it on first launch, and later adds any settings it doesn't have yet.
// Standard C++ only (no game code), so it can be tested outside the game.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

struct Settings
{
	// [Features]
	bool mainHandScroll{ true };
	bool blockSortOnUp{ true };
	bool mainHandSwitchesPane{ true };
	bool offHandStaysInPane{ true };
	bool quantitySteps{ true };
	bool swapSticks{ false };

	// [Scrolling]
	float scrollSpeedGentle{ 20.0f };
	float scrollSpeedFull{ 120.0f };
	float deadzone{ 0.2f };

	// [QuantityBox]
	int offHandLeftRight{ 1 };
	int offHandUpDown{ 5 };
	int mainHandLeftRight{ 10 };
	int mainHandUpDown{ 100 };

	// [Acceleration]
	bool  accelerateScrolling{ true };
	bool  accelerateQuantity{ true };
	float accelerationDelay{ 5.0f };
	float accelerationMultiplier{ 5.0f };

	// [Debug]
	bool detailedLog{ false };

	bool operator==(const Settings&) const = default;

	using Warn = std::function<void(const std::string&)>;

	// Reads an INI file. Anything missing or invalid keeps its default, and a_warn
	// is told about every line that couldn't be used.
	static Settings Parse(const std::string& a_text, const Warn& a_warn)
	{
		Settings   result;
		const auto options = result.Options();

		std::istringstream file(a_text);
		std::string        line;
		int                number = 0;
		while (std::getline(file, line)) {
			++number;
			std::string_view text = line;
			if (number == 1 && text.starts_with("\xEF\xBB\xBF")) {
				text.remove_prefix(3);  // UTF-8 marker that Notepad may add
			}
			text = Trim(text.substr(0, text.find_first_of(";#")));
			if (text.empty() || text.front() == '[') {
				continue;  // every name is unique, so sections are only for reading
			}

			const auto where = "INI line " + std::to_string(number) + ": ";
			const auto equals = text.find('=');
			if (equals == std::string_view::npos) {
				a_warn(where + "expected Name = value, ignored");
				continue;
			}

			const auto name = Trim(text.substr(0, equals));
			const auto value = Trim(text.substr(equals + 1));
			const auto option = std::find_if(options.begin(), options.end(),
				[&](const Option& a_option) { return SameText(a_option.name, name); });
			if (option == options.end()) {
				a_warn(where + "unknown setting \"" + std::string(name) + "\", ignored");
			} else if (!option->Set(value, where, a_warn)) {
				a_warn(where + "\"" + std::string(value) + "\" isn't a valid value for " + option->name + ", using the default");
			}
		}
		return result;
	}

	// One setting, for the MCM. On/off settings are 1 and 0.
	struct Value
	{
		float current;
		float standard;  // the default
		float low;
		float high;
	};

	std::optional<Value> Find(std::string_view a_name)
	{
		Settings defaults;
		for (const auto& option : Options()) {
			if (SameText(option.name, a_name)) {
				const auto standard = defaults.Named(option.name).Get();
				return Value{ option.Get(), standard, option.low, option.high };
			}
		}
		return std::nullopt;
	}

	// The whole file, with every setting at its default.
	static std::string DefaultText()
	{
		return Complete(
			"; Settings for SkyUI VR - Improved Controls\r\n"
			";\r\n"
			"; Changes take effect the next time you open an inventory, container, trading,\r\n"
			"; gift, magic or crafting menu. You don't need to restart the game. If you\r\n"
			"; installed the MCM, you can change these settings there instead.\r\n"
			";\r\n"
			"; Main hand and off hand: normally the main hand is the right stick and the off\r\n"
			"; hand is the left stick. The game's left-handed mode reverses them, and so does\r\n"
			"; SwapSticks below.\r\n"
			";\r\n"
			"; For on/off settings, 1 = on and 0 = off. If you delete a setting, it comes back\r\n"
			"; with its default the next time the game starts. Delete the file to reset it all.\r\n");
	}

	// Adds the settings that a_text doesn't have, at their defaults, each next to
	// its neighbours. Everything already there stays exactly as it was.
	static std::string Complete(const std::string& a_text)
	{
		if (!CanEdit(a_text)) {
			return a_text;
		}

		Settings   defaults;
		const auto options = defaults.Options();
		const bool windows = a_text.find('\n') == std::string::npos || a_text.find("\r\n") != std::string::npos;
		const std::string end = windows ? "\r" : "";
		auto       lines = Split(a_text);

		for (std::size_t i = 0; i < options.size(); ++i) {
			const auto& option = options[i];
			if (LineOf(lines, option.name)) {
				continue;
			}

			std::vector<std::string> block{ end };
			std::istringstream       comment(option.comment);
			for (std::string line; std::getline(comment, line);) {
				block.push_back("; " + line + end);
			}
			block.push_back(std::string(option.name) + " = " + option.Format(option.Get()) + end);

			// Put it after the closest earlier setting of its section, else at the
			// top of the section, else in a new section at the end.
			std::optional<std::size_t> after;
			for (std::size_t j = i; j-- > 0 && !after && SameText(options[j].section, option.section);) {
				after = LineOf(lines, options[j].name);
			}
			if (!after) {
				after = LineOfSection(lines, option.section);
			}
			if (!after) {
				while (!lines.empty() && Trim(lines.back()).empty()) {
					lines.pop_back();
				}
				if (!lines.empty()) {
					if (windows && !lines.back().ends_with('\r')) {
						lines.back() += '\r';
					}
					lines.insert(lines.end(), 2, end);
				}
				lines.push_back("[" + std::string(option.section) + "]" + end);
				after = lines.size() - 1;
			} else if (*after + 1 == lines.size() && windows && !lines.back().ends_with('\r')) {
				lines.back() += '\r';  // the last line had no line break
			}
			lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(*after) + 1, block.begin(), block.end());
		}
		return Join(lines, a_text);
	}

	// Changes one setting, and leaves the rest of the file as it was. Returns
	// nothing if there's no such setting or the file can't be edited.
	static std::optional<std::string> Change(const std::string& a_text, std::string_view a_name, float a_value)
	{
		if (!CanEdit(a_text) || !std::isfinite(a_value)) {
			return std::nullopt;
		}
		Settings    defaults;
		const auto* name = [&]() -> const char* {
			for (const auto& option : defaults.Options()) {
				if (SameText(option.name, a_name)) {
					return option.name;
				}
			}
			return nullptr;
		}();
		if (!name) {
			return std::nullopt;
		}

		const auto value = defaults.Named(name).Format(a_value);
		const auto full = Trim(a_text).empty() ? DefaultText() : Complete(a_text);
		auto       lines = Split(full);
		for (auto& line : lines) {  // all of them, in case it's there twice
			if (NameOn(line) && SameText(*NameOn(line), name)) {
				const auto equals = line.find('=');
				const auto stop = (std::min)(line.find_first_of(";#", equals), line.size());
				const auto old = Trim(std::string_view(line).substr(equals + 1, stop - equals - 1));
				if (old.empty()) {
					line.insert(equals + 1, " " + value);
				} else {
					line.replace(static_cast<std::size_t>(old.data() - line.data()), old.size(), value);
				}
			}
		}
		return Join(lines, full);
	}

	// Files saved by Notepad as "Unicode" (UTF-16) can't be read or edited here.
	static bool CanEdit(const std::string& a_text)
	{
		return a_text.find('\0') == std::string::npos;
	}

private:
	struct Option
	{
		const char* section;
		const char* name;
		const char* comment;
		bool*       flag{ nullptr };
		int*        whole{ nullptr };
		float*      real{ nullptr };
		float       low{ 0.0f };
		float       high{ 1.0f };

		[[nodiscard]] float Get() const
		{
			return flag ? (*flag ? 1.0f : 0.0f) : (whole ? static_cast<float>(*whole) : *real);
		}

		// The text for a value, once it's within limits.
		[[nodiscard]] std::string Format(float a_value) const
		{
			if (flag) {
				return a_value != 0.0f ? "1" : "0";
			}
			const float limited = std::clamp(a_value, low, high);
			if (whole) {
				return std::to_string(static_cast<int>(std::round(limited)));
			}
			char       text[32]{};
			const auto rounded = static_cast<float>(std::round(static_cast<double>(limited) * 1000.0) / 1000.0);
			const auto result = std::to_chars(std::begin(text), std::end(text), rounded, std::chars_format::fixed);
			return std::string(text, result.ptr);
		}

		bool Set(std::string_view a_text, const std::string& a_where, const Warn& a_warn) const
		{
			if (flag) {
				for (auto yes : { "1", "true", "yes", "on" }) {
					if (SameText(a_text, yes)) {
						*flag = true;
						return true;
					}
				}
				for (auto no : { "0", "false", "no", "off" }) {
					if (SameText(a_text, no)) {
						*flag = false;
						return true;
					}
				}
				return false;
			}

			std::string text(a_text);
			std::replace(text.begin(), text.end(), ',', '.');  // decimal comma
			float      value = 0.0f;
			const auto end = text.data() + text.size();
			const auto [stop, error] = std::from_chars(text.data(), end, value);
			if (error != std::errc{} || stop != end || !std::isfinite(value)) {
				return false;
			}
			if (whole && value != std::floor(value)) {
				return false;
			}

			const float limited = std::clamp(value, low, high);
			if (limited != value) {
				a_warn(a_where + name + " is out of range, using " + std::to_string(limited));
			}
			if (whole) {
				*whole = static_cast<int>(limited);
			} else {
				*real = limited;
			}
			return true;
		}
	};

	std::vector<Option> Options()
	{
		return {
			{ .section = "Features", .name = "MainHandScroll",
				.comment = "Main-hand up/down scrolls the list without moving the selection.\n"
				"Off: it moves the selection one item at a time, like the other stick.",
				.flag = &mainHandScroll },
			{ .section = "Features", .name = "BlockSortOnUp",
				.comment = "Pushing up at the top of a list no longer changes the sorting.\n"
				"You can still sort by clicking the column headers with the pointer.",
				.flag = &blockSortOnUp },
			{ .section = "Features", .name = "MainHandSwitchesPane",
				.comment = "Containers and trading: main-hand left/right switches to the other pane.\n"
				"Off: it changes categories, like the other stick.",
				.flag = &mainHandSwitchesPane },
			{ .section = "Features", .name = "OffHandStaysInPane",
				.comment = "Containers and trading: off-hand left never switches to the other pane.\n"
				"At the first category it goes around to the last one instead.",
				.flag = &offHandStaysInPane },
			{ .section = "Features", .name = "QuantitySteps",
				.comment = "Use the step sizes in [QuantityBox] below.\n"
				"Off: both sticks change the amount by 1, with left/right only.",
				.flag = &quantitySteps },
			{ .section = "Features", .name = "SwapSticks",
				.comment = "Swap what the two sticks do in these menus, for southpaw sticks in right-handed\n"
				"mode, or right-handed sticks in left-handed mode. Buttons aren't affected.",
				.flag = &swapSticks },
			{ .section = "Scrolling", .name = "ScrollSpeedGentle",
				.comment = "Main-hand scroll speed for small pushes, in rows per second (1 to 1000). The less\n"
				"you push, the slower it goes. For comparison, holding the off-hand stick moves\n"
				"about 9.5 rows per second.",
				.real = &scrollSpeedGentle, .low = 1.0f, .high = 1000.0f },
			{ .section = "Scrolling", .name = "ScrollSpeedFull",
				.comment = "Main-hand scroll speed with the stick pushed all the way (1 to 1000).",
				.real = &scrollSpeedFull, .low = 1.0f, .high = 1000.0f },
			{ .section = "Scrolling", .name = "Deadzone",
				.comment = "How far a stick must move before it counts (0.05 to 0.8).\n"
				"Raise this if the list moves when you aren't touching the stick.",
				.real = &deadzone, .low = 0.05f, .high = 0.8f },
			{ .section = "QuantityBox", .name = "OffHandLeftRight",
				.comment = "How many items each off-hand left/right step adds or removes (1 or more).",
				.whole = &offHandLeftRight, .low = 1.0f, .high = 100000.0f },
			{ .section = "QuantityBox", .name = "OffHandUpDown",
				.comment = "The same for off-hand up/down. Up adds, down removes.",
				.whole = &offHandUpDown, .low = 1.0f, .high = 100000.0f },
			{ .section = "QuantityBox", .name = "MainHandLeftRight",
				.comment = "The same for main-hand left/right.",
				.whole = &mainHandLeftRight, .low = 1.0f, .high = 100000.0f },
			{ .section = "QuantityBox", .name = "MainHandUpDown",
				.comment = "The same for main-hand up/down.",
				.whole = &mainHandUpDown, .low = 1.0f, .high = 100000.0f },
			{ .section = "Acceleration", .name = "AccelerateScrolling",
				.comment = "Speed up main-hand list scrolling after the stick has been held all the way for a\n"
				"while. Easing off or letting go returns to normal speed.",
				.flag = &accelerateScrolling },
			{ .section = "Acceleration", .name = "AccelerateQuantity",
				.comment = "The same for the quantity box, on both sticks (needs QuantitySteps = 1).",
				.flag = &accelerateQuantity },
			{ .section = "Acceleration", .name = "AccelerationDelay",
				.comment = "Seconds at full tilt before acceleration starts (0 to 30).",
				.real = &accelerationDelay, .low = 0.0f, .high = 30.0f },
			{ .section = "Acceleration", .name = "AccelerationMultiplier",
				.comment = "How many times faster it gets (1 to 100). 2 = twice as fast.",
				.real = &accelerationMultiplier, .low = 1.0f, .high = 100.0f },
			{ .section = "Debug", .name = "DetailedLog",
				.comment = "Write every stick movement and list change to the log. Only for finding problems.",
				.flag = &detailedLog },
		};
	}

	Option Named(const char* a_name)
	{
		const auto options = Options();
		return *std::find_if(options.begin(), options.end(), [&](const Option& a_option) { return SameText(a_option.name, a_name); });
	}

	static std::vector<std::string> Split(const std::string& a_text)
	{
		std::vector<std::string> lines;
		std::istringstream       text(a_text);
		for (std::string line; std::getline(text, line);) {
			lines.push_back(line);
		}
		return lines;
	}

	// Ends with a line break unless a_original has the same lines and didn't.
	static std::string Join(const std::vector<std::string>& a_lines, const std::string& a_original)
	{
		std::string text;
		for (const auto& line : a_lines) {
			text += line + '\n';
		}
		if (text.size() == a_original.size() + 1 && text.starts_with(a_original)) {
			text.pop_back();
		}
		return text;
	}

	// The setting on this line, if there is one.
	static std::optional<std::string_view> NameOn(std::string_view a_line)
	{
		if (a_line.starts_with("\xEF\xBB\xBF")) {
			a_line.remove_prefix(3);
		}
		const auto text = Trim(a_line.substr(0, a_line.find_first_of(";#")));
		const auto equals = text.find('=');
		if (equals == std::string_view::npos || text.front() == '[') {
			return std::nullopt;
		}
		return Trim(text.substr(0, equals));
	}

	static std::optional<std::size_t> LineOf(const std::vector<std::string>& a_lines, const char* a_name)
	{
		for (std::size_t i = a_lines.size(); i-- > 0;) {
			const auto name = NameOn(a_lines[i]);
			if (name && SameText(*name, a_name)) {
				return i;
			}
		}
		return std::nullopt;
	}

	static std::optional<std::size_t> LineOfSection(const std::vector<std::string>& a_lines, const char* a_section)
	{
		const auto header = "[" + std::string(a_section) + "]";
		for (std::size_t i = 0; i < a_lines.size(); ++i) {
			std::string_view line = a_lines[i];
			if (line.starts_with("\xEF\xBB\xBF")) {
				line.remove_prefix(3);
			}
			if (SameText(Trim(line.substr(0, line.find_first_of(";#"))), header)) {
				return i;
			}
		}
		return std::nullopt;
	}

	static std::string_view Trim(std::string_view a_text)
	{
		const auto first = a_text.find_first_not_of(" \t\r");
		if (first == std::string_view::npos) {
			return {};
		}
		return a_text.substr(first, a_text.find_last_not_of(" \t\r") - first + 1);
	}

	static bool SameText(std::string_view a_left, std::string_view a_right)
	{
		return std::equal(a_left.begin(), a_left.end(), a_right.begin(), a_right.end(), [](char a_a, char a_b) {
			return std::tolower(static_cast<unsigned char>(a_a)) == std::tolower(static_cast<unsigned char>(a_b));
		});
	}
};
