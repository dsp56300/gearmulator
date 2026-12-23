# Lua Scripting for Gearmulator Skins

Gearmulator integrates Lua 5.4 into the RmlUi skin framework, allowing skin authors to create dynamic UI behavior without C++ code. Lua scripts can read and write synth parameters, react to parameter changes, and manipulate the DOM.

For full RmlUi documentation (RML elements, RCSS properties, data bindings, events), see the official RmlUi documentation at https://mikke89.github.io/RmlUi/

## Quick Start

Add a `<script>` block in your RML file's `<head>` section:

```html
<rml>
  <head>
    <link type="text/rcss" href="myskin.rcss"/>
    <script>
      function onBodyLoad()
        local val = params.get("Osc1Pitch")
        Log.Message(Log.logtype.info, "Osc1Pitch = " .. val)
      end
    </script>
  </head>
  <body onload="onBodyLoad()">
    ...
  </body>
</rml>
```

### Script Execution Timing

- `<script>` blocks in `<head>` run during document parsing, **before** `<body>` elements exist. Define functions here but do not access DOM elements.
- Use `onload="myFunction()"` on `<body>` to run code after all elements are created but before layout is computed.
- Use `onshow="myFunction()"` on an element to run code when that element becomes visible. Layout is computed at this point, so `offset_width`/`offset_height` return correct values.
- Inline event handlers like `onclick="..."` receive `event`, `element`, and `document` as parameters.

### Globals

| Global | Type | Description |
|--------|------|-------------|
| `document` | ElementDocument | The current RML document. Available in `<script>` blocks and event handlers. |
| `controls` | table | Dynamic parameter binding, combo choices, tab selection and one-shot redraws. |
| `params` | table | Parameter API for reading/writing synth parameters and subscribing to changes. |
| `midi` | table | Live note on/off events, the current pitch bend and channel pressure. |
| `audio` | table | Levels of the output channels, for meters. |
| `leds` | table | Front panel LEDs of the emulated device. |
| `rom` | table | The ROMs the product can switch between, the selected one, and switching. |
| `Log` | table | RmlUi logging. Use `Log.Message(Log.logtype.info, "message")`. |
| `rmlui` | table | RmlUi core API (contexts, font loading, etc.). |

## Parameter API (`params`)

### Reading Values

```lua
-- Get raw integer value (current part)
local value = params.get("Osc1Pitch")

-- Get for a specific part
local value = params.get("Osc1Pitch", 3)

-- Get for explicit "current" part
local value = params.get("Osc1Pitch", "current")

-- Get formatted display text
local text = params.getText("Osc1Pitch")
local text = params.getText("Osc1Pitch", 3)
```

The part argument is optional for all functions. When omitted, the current part is used.

### Writing Values

```lua
-- Set value on current part
params.set("Osc1Pitch", 64)

-- Set value on specific part
params.set("Osc1Pitch", 64, 3)
```

### Parameter Info

```lua
local info = params.getInfo("Osc1Pitch")
-- info.min          (integer) minimum value
-- info.max          (integer) maximum value
-- info.name         (string)  internal parameter name
-- info.displayName  (string)  human-readable name
-- info.defaultValue (integer) default value
-- info.isBool       (boolean) true if parameter is a toggle
-- info.isBipolar    (boolean) true if parameter is bipolar
```

### Subscribing to Changes

```lua
-- Subscribe to changes on current part (auto-rebinds when part changes)
local id = params.onChange("Osc1Pitch", function(value, text)
  -- value: raw integer
  -- text: formatted display string
end)

-- Subscribe to changes on a specific part
local id = params.onChange("Osc1Pitch", function(value, text)
  -- ...
end, 3)

-- Unsubscribe
params.removeListener(id)
```

When subscribing with the current part (default), the listener automatically rebinds to the new part's parameter when the current part changes. If the value differs between the old and new part, the callback fires immediately with the new value.

### Current Part

```lua
-- Get current part number (0-based)
local part = params.getCurrentPart()

-- Subscribe to part changes
local id = params.onPartChanged(function(newPart)
  -- newPart: 0-based part number
end)
```

### Lock Regions

The regions of the right-click menu's "Lock Regions" submenu. A locked region keeps its values when
a patch is loaded into its part.

```lua
-- All regions, sorted by id like the menu: { {id = "oscA", name = "Oscillator 1"}, ... }
for _, region in ipairs(params.getRegions()) do
  Log.Message(Log.logtype.info, region.id .. " = " .. region.name)
end

-- Query and change a lock; the region is given by its id or by its name as the menu shows it
local locked = params.isRegionLocked("oscA")        -- current part
local locked = params.isRegionLocked("Filters", 3)  -- part 3
params.setRegionLocked("oscA", true)                -- current part
params.setRegionLocked("Oscillator 1", false, 3)

-- Get told whenever a lock changes, from the menu, from a script or from anywhere else
local id = params.onRegionLockChanged(function(regionId, locked, part)
  -- regionId: the region's id even if it was locked by name
  -- part:     0-based, for every part, not only the current one
end)
params.removeListener(id)
```

A region that is not known raises a Lua error. Some regions combine others, such as `filters`:
locking it locks the parameters of its subregions, but `isRegionLocked("filterA")` stays false,
the same way the menu shows it.

## Dynamic controls (`controls`)

Keep a fixed parameter on the RML element with `param="..."`. When a control edits a different parameter after a selection change, rebind it from Lua. The framework handles gestures, host automation, MIDI Learn, reset and fine drag.

```lua
function controls.onReady()
    controls.options("note", {"36", "37", "38"})
    controls.bind("pitch", "Note36Pitch", 0)
    document:GetElementById("note"):AddEventListener("change", function(ev)
        local note = 36 + math.floor(ev.parameters.value)
        controls.bind("pitch", "Note"..note.."Pitch", 0)
    end)
end
```

- `controls.onReady(nowMs)` runs once before the first update with a loaded document. Install listeners here. The first layout may still be pending.
- `controls.bind(id, parameter[, part])` replaces the binding on a control in the main document. Parts start at zero. Omitting the part follows the current part. Set the element's `parammin` and `parammax` attributes before binding to narrow a gesture range.
- `controls.options(id, entries)` fills a combo. Plain strings have values starting at zero. Use pairs such as `{{"Off", 0}, {"Card A", 5}}` for sparse values. Changing a bound list preserves the parameter range, including values absent from the list.
- `controls.selectTab(id)` selects the framework tab containing the specified element and returns whether selection succeeded.

Use `controls.requestFrame()` for intermittent changes. Define `controls.onFrame(nowMs)` to apply pending DOM changes before the next update. Multiple immediate requests share a callback. A positive integer delay in milliseconds schedules a one-shot wakeup. The earliest pending deadline wins. Request another frame from the callback if work remains. For a continuous animation, see frame events below.

## Frame Events (Animation)

Anything that has to keep moving on its own - an oscilloscope, a VU meter, a scrolling
marquee - needs a clock, because parameter callbacks only fire when a value changes. A
document receives a `frame` event once per rendered frame if, and only if, it declares an
`onframe` handler on its `<body>`:

```html
<body onframe="onFrame(event)">
```

```lua
function onFrame(event)
  local time  = event.parameters['time']   -- seconds since the editor was opened
  local delta = event.parameters['delta']  -- seconds since the previous frame event

  local needle = document:GetElementById("needle")
  needle.style.left = tostring(200 + 180 * math.sin(time * 2)) .. "dp"
end
```

Always drive movement from `delta` (or from `time`) rather than counting frames, the frame
rate is not guaranteed and differs per machine.

To use `AddEventListener` instead of an inline handler, declare an empty attribute -
`<body onframe="">` - because the attribute is what opts the document in:

```lua
document:AddEventListener("frame", function(event)
  -- ...
end)
```

Notes:

- The event does not bubble and cannot be interrupted, it is dispatched on the document.
- Frame events stop while the editor is hidden or minimized, and resume when it comes back.
  `delta` reports the real interval between two frame events, so an animation driven by it
  picks up where it should rather than jumping.
- The rate is capped at 60 Hz. Setting `refreshRateLimitHz` in the plugin's config XML
  lowers (or raises, up to 300) that limit and paces the whole user interface with it.
- A skin that does not declare `onframe` costs nothing but an attribute lookup per frame,
  and leaves the editor idling at its usual two updates per second.

## MIDI Notes (`midi`)

Notes played into the plugin never reach the parameter API - they go straight to the emulated
hardware - so a skin cannot draw a keyboard from `params` alone. The `midi` table reports them
as they arrive:

```lua
midi.onNoteOn(function(note, velocity, channel)
  -- note 0-127, velocity 1-127, channel 1-16
  local key = document:GetElementById("key" .. note)
  if key then key:SetClass("pressed", true) end
end)

midi.onNoteOff(function(note, channel)
  local key = document:GetElementById("key" .. note)
  if key then key:SetClass("pressed", false) end
end)
```

Both return an id for `midi.removeListener(id)`.

Notes are reported whatever their source - the host, a connected controller, or the plugin's own
editor - and before MIDI Learn or program change routing can consume them, so a key mapped to
something else still lights up.

**A note on with velocity 0 arrives as a note off**, which is how a lot of gear and many DAWs
release a note. Handling it any other way leaves keys stuck down, so `onNoteOff` fires for it
and `onNoteOn` does not.

Callbacks run on the UI thread even though the notes arrive on the audio thread, so a callback
can touch the DOM directly. A skin that registers no note callbacks costs nothing per event.

Only note on and note off are reported. Control changes, pitch bend and aftertouch are not,
because a mod wheel or an automation lane produces them by the thousand and a skin cannot keep
up with that on the UI thread.

### Pitch Bend and Channel Pressure

Pitch bend and channel pressure are not reported either, but their current value can be read at
any time, typically from a frame event:

```lua
function onFrame(event)
  local bend = midi.getPitchBend(1)              -- channel 1: -8192 to 8191, 0 is the centre
  local pressure = midi.getChannelPressure(1)    -- channel 1: 0-127

  document:GetElementById("wheel").style.top = tostring(100 - bend / 8192 * 80) .. "dp"
end
```

Both hold the last value received on that channel, from the host, a connected controller or the
plugin's own editor, the same sources the note callbacks see. A Reset All Controllers message
(controller 121) returns both to 0. Channels count from 1 to 16; any other channel returns `nil`.

They are kept per MIDI channel, not per part. To follow a part, read the MIDI channel it listens
on from its parameters. Poly pressure (per note) is not tracked. Reading them is cheap enough to
do every frame.

## Front Panel LEDs (`leds`)

The LEDs of the emulated device, as the firmware drives them:

```lua
function onFrame(event)
  local lfo1 = leds.get("lfo1")   -- 0 is off, 1 fully lit, nil if the device has no such LED
  if lfo1 then
    document:GetElementById("myLed").style.opacity = tostring(lfo1 ^ 0.2)
  end
end
```

The value is linear, the share of time the LED is lit. The LEDs the plugin draws itself show
`value ^ 0.2`, which looks closer to the hardware; raise to that power to match them.

| Product | LEDs |
|---------|------|
| Osirus | `lfo1`, `lfo2` (the LFO 2/3 LED) |
| OsTIrus, Virus TI / TI2 | `lfo1`, `lfo2`, `lfo3`, `logo` |
| OsTIrus, Virus TI Snow | `logo` (it pulses with the tempo) |

An LFO LED follows the LFO's waveform and rate, which makes it a cheap way to animate something in
time with an LFO. The value is updated once per audio block. Products not listed have no LEDs
here yet and return `nil` for every name.

## Output Levels (`audio`)

Levels of the plugin's output channels, for meters:

```lua
local count = audio.getOutputCount()        -- number of output channels, 0 before audio was processed
local peak, rms = audio.getOutputLevel(0)   -- channel 0, the first output's left channel
```

Both levels are linear, 1.0 is full scale (`20 * math.log(peak, 10)` gives dBFS). The peak holds
the highest sample and then falls by 20 dB in 1.5 seconds; the RMS is averaged over about 300 ms.
A channel that does not exist returns `nil`. Channels count from 0 across all outputs, two per
stereo output, so a part routed to its own output is metered there.

Read them from a frame event, which runs once per rendered frame:

```lua
function onFrame(event)
  local peak, rms = audio.getOutputLevel(0)
  if peak then
    document:GetElementById("meterL").style.width = tostring(math.floor(peak * 300)) .. "dp"
  end
end
```

Levels are only measured while a skin reads them: the first `getOutputLevel` call turns the
measurement on, so the levels start to move with the next audio block. A skin that never calls it
costs nothing on the audio thread.

## Skin Variables (`skinvars`)

State that belongs to the skin rather than to the synth - which knobs a skin has linked
together, which of its own pages was open - has nowhere to live in the parameter set, and a
plain Lua variable is gone as soon as the editor closes. `skinvars` is a small store for
exactly that, in two scopes:

| scope | lives in | survives |
|-------|----------|----------|
| `"instance"` | the plugin state | saved and loaded with the host project, per instance |
| `"global"` | the plugin config file | every instance, every project, until changed |

```lua
skinvars.set("oscLink", 1)                  -- instance scope, the default
skinvars.set("theme", "dark", "global")     -- shared by every instance

local link  = skinvars.get("oscLink")       -- instance first, then global, nil if neither
local theme = skinvars.get("theme", "global")
```

Values are numbers or strings. A number comes back as a number and a string as a string, so
`"7"` and `7` stay apart. Booleans are accepted and stored as 1 and 0.

**Reading without a scope answers from the instance first and falls back to the global**, which
is what makes a skin-wide default work: ship the default in the global scope, and let a project
override it for one instance without disturbing the others.

### Reacting to changes

```lua
local id = skinvars.onChange("oscLink", function(value, scope)
  -- scope is "instance" or "global"
end)

skinvars.removeListener(id)
```

Passing a scope as the third argument limits the callback to changes in that scope:

```lua
skinvars.onChange("theme", onThemeChanged, "global")
```

A callback registered without a scope fires for both, and the value it receives is what a plain
`get()` would answer - so if an instance value shadows the global one, a change to the global
reports the instance value. Ask for the scope explicitly when that matters.

Loading a project reports every instance-scope variable it carries as a change, so a skin that
rebuilds its UI in the callback picks a restored project up on its own.

### Removing

```lua
skinvars.remove("oscLink")            -- instance scope
skinvars.remove("theme", "global")
```

Global variables are stored one per key in the plugin's config XML, prefixed `skinvar_`, and
written as soon as they change.

## ROM Selection (`rom`)

The ROMs a product can switch between, the same list the ROM selector of the stock skins shows:

```lua
for i, name in ipairs(rom.getNames()) do       -- the index of a ROM is i - 1
  Log.Message(Log.logtype.info, (i - 1) .. ": " .. name)
end

local name, index = rom.getSelected()          -- the running ROM, index 0-based, nil if there is no list
```

`rom.select` switches to another ROM, given by its name or its index:

```lua
local ok = rom.select("firmware (TI2)")        -- as getNames() lists it, or rom.select(1)
```

The device starts again with the new ROM, with the current patches, so this takes a moment.
`select` returns false if there is no such ROM or the device does not start with it; the
previous ROM keeps running then.

### Reacting to changes

```lua
local id = rom.onChange(function(name, index)
  document:GetElementById("romName").inner_rml = name
end)

rom.removeListener(id)
```

The callback runs whenever another ROM gets selected: from the ROM selector, from `rom.select`,
or because the host loaded a project that uses another one. It also runs when Reboot Device found
new ROMs, with the list grown and the selection unchanged. It does not run for the ROM that is
selected when it is registered; read that one with `rom.getSelected()`.

The selected ROM is saved with the project, per instance, so a skin does not have to store it.
To remember something across instances, such as the ROM a skin should offer first, keep its name
in a global skin variable:

```lua
rom.onChange(function(name)
  skinvars.set("lastRom", name, "global")
end)
```

| Product | ROMs |
|---------|------|
| Osirus, OsTIrus | every Virus ROM found, named by file and model, such as `firmware (TI2)` |
| JE-8086 | every JP-8000 and JP-8080 ROM found |
| Nodal Red 2x, Vavra, Xenia | none, they run the one ROM they find: `getNames()` is empty, `getSelected()` is nil, `select` returns false and the callback never runs |

## DOM Manipulation

The `document` global provides access to the RmlUi DOM:

```lua
-- Find elements
local elem = document:GetElementById("myElement")

-- Read/write styles
elem.style.width = "100px"
elem.style.height = "50px"
elem.style["background-color"] = "#ff0000"

-- Read computed size (in px, available after layout)
local w = elem.offset_width
local h = elem.offset_height

-- Add/remove CSS classes
elem:SetClass("active", true)
elem:SetClass("hidden", false)

-- Read/write attributes
local val = elem:GetAttribute("id")
elem:SetAttribute("data-value", "42")

-- Read/write inner RML
elem.inner_rml = '<div class="child">Hello</div>'

-- Navigate
local parent = elem.parent_node
local first = elem.first_child
local doc = elem.owner_document
```

## Logging

```lua
Log.Message(Log.logtype.info, "informational message")
Log.Message(Log.logtype.warning, "warning message")
Log.Message(Log.logtype.error, "error message")
```

Log levels: `always`, `error`, `warning`, `info`, `debug`.

## Example: Arpeggiator User Pattern Visualization

This example creates a bar graph showing the arpeggiator step pattern, with bar width controlled by step length and height by step velocity:

**RML (in `<head>`):**
```html
<style>
  .arp-bar {
    position: absolute;
    bottom: 0px;
    background-color: #ffffffdd;
  }
  .arp-bar-even { background-color: #ccddffcc; }
  .arp-bar-odd  { background-color: #ddccffcc; }
  .arp-bar-inactive { background-color: #aaaaaa55; }
</style>
<script>
  local STEPS = 32
  local bars = {}
  local container = nil

  function updateArpBar(step)
    local bar = bars[step]
    if bar == nil or container == nil then return end

    local cw = container.offset_width
    local ch = container.offset_height
    if cw <= 0 or ch <= 0 then return end
    local stepMaxW = cw / STEPS

    local length   = params.get("Step " .. step .. " Length")
    local velocity = params.get("Step " .. step .. " Velocity")
    local bitfield = params.get("Step " .. step .. " Bitfield")
    local patLen   = params.get("Arpeggiator/UserPatternLength")

    local active = (step - 1) <= patLen and bitfield > 0

    bar.style.left   = math.floor((step - 1) * stepMaxW) .. "px"
    bar.style.width  = math.floor((length / 127) * stepMaxW) .. "px"
    bar.style.height = math.floor((velocity / 127) * ch) .. "px"

    bar:SetClass("arp-bar-inactive", not active)
  end

  function updateAllArpBars()
    for i = 1, STEPS do updateArpBar(i) end
  end

  function initArp()
    container = document:GetElementById("LuaArpUserGraphics")
    for i = 1, STEPS do
      bars[i] = document:GetElementById("arp-bar-" .. i)
    end
    for i = 1, STEPS do
      local step = i
      params.onChange("Step " .. step .. " Length",    function() updateArpBar(step) end)
      params.onChange("Step " .. step .. " Velocity",  function() updateArpBar(step) end)
      params.onChange("Step " .. step .. " Bitfield",  function() updateArpBar(step) end)
    end
    params.onChange("Arpeggiator/UserPatternLength", function() updateAllArpBars() end)
  end
</script>
```

**RML (in `<body>`):**
```html
<body onload="initArp()">
  ...
  <div id="LuaArpUserGraphics" onshow="updateAllArpBars()"
       style="width: 1921dp; height: 476dp; position: relative; overflow: hidden;">
    <div id="arp-bar-1"  class="arp-bar arp-bar-odd"/>
    <div id="arp-bar-2"  class="arp-bar arp-bar-even"/>
    <!-- ... bars 3-31 ... -->
    <div id="arp-bar-32" class="arp-bar arp-bar-even"/>
  </div>
  ...
</body>
```

Key patterns used:
- `onload` on `<body>` for initialization (element lookup + parameter subscriptions)
- `onshow` on the container for initial/repeated rendering (layout is computed at this point)
- `offset_width`/`offset_height` for size-independent layout (values are in px)
- `params.onChange` with default current part for automatic part tracking

## Debugging

### RmlUi Debugger

Gearmulator includes the RmlUi visual debugger. To enable it, open the plugin's settings and enable it in the Skin section. The debugger overlay will appear immediately.

The debugger provides:

- **Element Info** - Inspect any element's computed styles, box model, attributes, and classes by clicking on it.
- **DOM Tree** - Browse the full document hierarchy to verify that Lua-created or Lua-modified elements are structured correctly.
- **Event Log** - View all RmlUi log messages, including Lua errors, warnings, and `Log.Message` output. This is the primary way to see Lua debug output and diagnose script errors.

### Debug Logging from Lua

Use `Log.Message` to write to the RmlUi event log:

```lua
Log.Message(Log.logtype.info, "debug: value = " .. tostring(myVar))
```

These messages appear in the debugger's Event Log panel. Lua errors (syntax errors, runtime errors, timeouts) are also logged there automatically with full stack tracebacks.

## Safety

### Sandboxed Standard Libraries

Only safe Lua standard libraries are loaded: `base`, `coroutine`, `table`, `string`, `math`, `utf8`. The following are **not available**:

| Library | Reason |
|---------|--------|
| `io` | Filesystem access |
| `os` | Shell commands, file operations |
| `package` | Loading arbitrary native code via `require` |
| `debug` | Internal state inspection/modification |

### Execution Timeout

Scripts are limited to 3 seconds of execution time. If a script exceeds this limit (e.g., an infinite loop), it is terminated with an error message and the plugin continues normally. The timeout applies to all Lua execution: inline scripts, external scripts, event handlers, and parameter callbacks.

### Error Handling

All Lua errors are caught via protected calls (`lua_pcall`). Errors are logged as warnings through the RmlUi logging system and never crash the plugin or DAW. A full stack traceback is included in the error message.

## Adding Lua Files to Skins

Place `.lua` files in the skin folder alongside `.rml`, `.rcss`, and image files. They are automatically compiled into the plugin's binary data and can be loaded from RML:

```html
<script src="myskin.lua"></script>
```
