#pragma once
// Settings from Data\SKSE\Plugins\SkyUI_VR-Control_Edit_Uvi.ini.
// Standard C++ only (no game code), so it can be tested outside the game.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <functional>
#include <istream>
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
	static Settings Parse(std::istream& a_file, const Warn& a_warn)
	{
		Settings   result;
		const auto options = result.Options();

		std::string line;
		int         number = 0;
		while (std::getline(a_file, line)) {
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

private:
	struct Option
	{
		const char* name;
		bool*       flag{ nullptr };
		int*        whole{ nullptr };
		float*      real{ nullptr };
		float       low{ 0.0f };
		float       high{ 0.0f };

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
			{ .name = "MainHandScroll", .flag = &mainHandScroll },
			{ .name = "BlockSortOnUp", .flag = &blockSortOnUp },
			{ .name = "MainHandSwitchesPane", .flag = &mainHandSwitchesPane },
			{ .name = "OffHandStaysInPane", .flag = &offHandStaysInPane },
			{ .name = "QuantitySteps", .flag = &quantitySteps },
			{ .name = "SwapSticks", .flag = &swapSticks },
			{ .name = "ScrollSpeedGentle", .real = &scrollSpeedGentle, .low = 1.0f, .high = 1000.0f },
			{ .name = "ScrollSpeedFull", .real = &scrollSpeedFull, .low = 1.0f, .high = 1000.0f },
			{ .name = "Deadzone", .real = &deadzone, .low = 0.05f, .high = 0.8f },
			{ .name = "OffHandLeftRight", .whole = &offHandLeftRight, .low = 1.0f, .high = 100000.0f },
			{ .name = "OffHandUpDown", .whole = &offHandUpDown, .low = 1.0f, .high = 100000.0f },
			{ .name = "MainHandLeftRight", .whole = &mainHandLeftRight, .low = 1.0f, .high = 100000.0f },
			{ .name = "MainHandUpDown", .whole = &mainHandUpDown, .low = 1.0f, .high = 100000.0f },
			{ .name = "AccelerateScrolling", .flag = &accelerateScrolling },
			{ .name = "AccelerateQuantity", .flag = &accelerateQuantity },
			{ .name = "AccelerationDelay", .real = &accelerationDelay, .low = 0.0f, .high = 30.0f },
			{ .name = "AccelerationMultiplier", .real = &accelerationMultiplier, .low = 1.0f, .high = 100.0f },
			{ .name = "DetailedLog", .flag = &detailedLog },
		};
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
