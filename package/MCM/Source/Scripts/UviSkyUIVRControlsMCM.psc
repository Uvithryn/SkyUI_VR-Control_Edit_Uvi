Scriptname UviSkyUIVRControlsMCM extends SKI_ConfigBase
{The optional MCM for SkyUI VR - Improved Controls. The settings are in the plugin's
INI file, not in the save, so they're the same for every character.}

; The plugin provides these. Names are the ones in the INI. On/off settings are 1 and 0.
bool Function IsPluginLoaded() global native
float Function GetSetting(string asName) global native
float Function GetDefault(string asName) global native
bool Function SetSetting(string asName, float afValue) global native

; One entry for each option on the page, filled in each time it's drawn.
string[] _names
string[] _infos
string[] _formats	; "" for on/off settings
float[] _lows
float[] _highs
float[] _steps
int[] _options
int _count
int _resetOption

Event OnConfigInit()
	ModName = "SkyUI VR Controls"
EndEvent

Event OnPageReset(string asPage)
	_names = new string[32]
	_infos = new string[32]
	_formats = new string[32]
	_lows = new float[32]
	_highs = new float[32]
	_steps = new float[32]
	_options = new int[32]
	_count = 0
	_resetOption = -1

	SetCursorFillMode(TOP_TO_BOTTOM)
	If !IsPluginLoaded()
		AddTextOption("The SKSE plugin isn't loaded, so there's nothing to set.", "")
		Return
	EndIf

	AddHeaderOption("Features")
	AddSwitch("MainHandScroll", "Main hand scrolls lists", "Main-hand up/down scrolls the list without moving the selection. Off: it moves the selection one item at a time.")
	AddSwitch("BlockSortOnUp", "Up doesn't change sorting", "Pushing up at the top of a list no longer changes the sorting. You can still sort by clicking the column headers with the pointer.")
	AddSwitch("MainHandSwitchesPane", "Main hand switches panes", "Containers and trading: main-hand left/right switches to the other pane. Off: it changes categories.")
	AddSwitch("OffHandStaysInPane", "Off hand stays in its pane", "Containers and trading: off-hand left never switches to the other pane. At the first category it goes around to the last one instead.")
	AddSwitch("QuantitySteps", "Quantity box steps", "Use the step sizes set on the right. Off: both sticks change the amount by 1, with left/right only.")
	AddSwitch("SwapSticks", "Swap the sticks", "Swap what the two sticks do in SkyUI's menus. Buttons aren't affected.")
	AddEmptyOption()
	AddHeaderOption("Scrolling")
	AddNumber("ScrollSpeedGentle", "Speed, small push", "{0} rows/s", 1.0, 200.0, 1.0, "Main-hand scroll speed for small pushes. The less you push, the slower it goes.")
	AddNumber("ScrollSpeedFull", "Speed, full tilt", "{0} rows/s", 5.0, 500.0, 5.0, "Main-hand scroll speed with the stick pushed all the way.")
	AddNumber("Deadzone", "Deadzone", "{2}", 0.05, 0.8, 0.01, "How far a stick must move before it counts. Raise this if the list moves when you aren't touching the stick.")

	SetCursorPosition(1)
	AddHeaderOption("Quantity box")
	AddNumber("OffHandLeftRight", "Off hand, left/right", "{0}", 1.0, 100.0, 1.0, "How many items each step adds or removes.")
	AddNumber("OffHandUpDown", "Off hand, up/down", "{0}", 1.0, 100.0, 1.0, "How many items each step adds or removes.")
	AddNumber("MainHandLeftRight", "Main hand, left/right", "{0}", 1.0, 100.0, 1.0, "How many items each step adds or removes.")
	AddNumber("MainHandUpDown", "Main hand, up/down", "{0}", 5.0, 1000.0, 5.0, "How many items each step adds or removes.")
	AddEmptyOption()
	AddHeaderOption("Acceleration")
	AddSwitch("AccelerateScrolling", "Speed up scrolling", "Speed up main-hand scrolling after the stick has been held all the way for a while.")
	AddSwitch("AccelerateQuantity", "Speed up the quantity box", "Make the quantity box's steps bigger after a stick has been held all the way for a while. Needs Quantity box steps.")
	AddNumber("AccelerationDelay", "Delay", "{1} s", 0.0, 30.0, 0.5, "Seconds at full tilt before it speeds up.")
	AddNumber("AccelerationMultiplier", "Multiplier", "{1}x", 1.0, 20.0, 0.5, "How many times faster it gets.")
	AddEmptyOption()
	AddHeaderOption("Other")
	AddSwitch("DetailedLog", "Detailed log", "Write every stick movement and list change to the log. Only for finding problems.")
	_resetOption = AddTextOption("Reset everything", "RESET")
EndEvent

Function AddSwitch(string asName, string asLabel, string asInfo)
	Remember(asName, asInfo, "", 0.0, 1.0, 1.0)
	_options[_count] = AddToggleOption(asLabel, GetSetting(asName) != 0.0)
	_count += 1
EndFunction

Function AddNumber(string asName, string asLabel, string asFormat, float afLow, float afHigh, float afStep, string asInfo)
	Remember(asName, asInfo, asFormat, afLow, afHigh, afStep)
	_options[_count] = AddSliderOption(asLabel, GetSetting(asName), asFormat)
	_count += 1
EndFunction

Function Remember(string asName, string asInfo, string asFormat, float afLow, float afHigh, float afStep)
	_names[_count] = asName
	_infos[_count] = asInfo
	_formats[_count] = asFormat
	_lows[_count] = afLow
	_highs[_count] = afHigh
	_steps[_count] = afStep
EndFunction

; Which entry an option is, or -1.
int Function IndexOf(int aiOption)
	int i = 0
	While i < _count
		If _options[i] == aiOption
			Return i
		EndIf
		i += 1
	EndWhile
	Return -1
EndFunction

; Saves a value, then shows what's in the INI, which is the old value if saving failed.
Function Change(int aiIndex, float afValue)
	bool saved = SetSetting(_names[aiIndex], afValue)
	float value = GetSetting(_names[aiIndex])
	If _formats[aiIndex] == ""
		SetToggleOptionValue(_options[aiIndex], value != 0.0)
	Else
		SetSliderOptionValue(_options[aiIndex], value, _formats[aiIndex])
	EndIf
	If !saved
		ShowMessage("Couldn't save the setting. Check that the INI file isn't read-only.", false)
	EndIf
EndFunction

Event OnOptionHighlight(int aiOption)
	int i = IndexOf(aiOption)
	If i >= 0
		SetInfoText(_infos[i])
	ElseIf aiOption == _resetOption
		SetInfoText("Set every option on this page back to its default.")
	EndIf
EndEvent

Event OnOptionSelect(int aiOption)
	If aiOption == _resetOption
		If ShowMessage("Set every option back to its default?")
			int n = 0
			bool saved = true
			While n < _count
				saved = SetSetting(_names[n], GetDefault(_names[n])) && saved
				n += 1
			EndWhile
			ForcePageReset()
			If !saved
				ShowMessage("Couldn't save the settings. Check that the INI file isn't read-only.", false)
			EndIf
		EndIf
		Return
	EndIf

	int i = IndexOf(aiOption)
	If i >= 0 && _formats[i] == ""
		If GetSetting(_names[i]) != 0.0
			Change(i, 0.0)
		Else
			Change(i, 1.0)
		EndIf
	EndIf
EndEvent

Event OnOptionDefault(int aiOption)
	int i = IndexOf(aiOption)
	If i >= 0
		Change(i, GetDefault(_names[i]))
	EndIf
EndEvent

Event OnOptionSliderOpen(int aiOption)
	int i = IndexOf(aiOption)
	If i < 0
		Return
	EndIf

	; The INI allows more than the slider usually shows, so make room for its value.
	float value = GetSetting(_names[i])
	float low = _lows[i]
	float high = _highs[i]
	If value < low
		low = value
	EndIf
	If value > high
		high = value
	EndIf
	SetSliderDialogStartValue(value)
	SetSliderDialogDefaultValue(GetDefault(_names[i]))
	SetSliderDialogRange(low, high)
	SetSliderDialogInterval(_steps[i])
EndEvent

Event OnOptionSliderAccept(int aiOption, float afValue)
	int i = IndexOf(aiOption)
	If i >= 0
		Change(i, afValue)
	EndIf
EndEvent
