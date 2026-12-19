#!/usr/bin/env python3
"""
extera2nano: ports an exteraGram plugin (.plugin, Python) to a nanoGram
plugin (.nano, Lua 5.4).

The Python code is parsed with `ast` and translated statement by statement.
A small runtime (`py` helpers) is put at the top of the result so Python
semantics that differ in Lua (0-based lists, `+` on strings, `in`, str
methods, `.format`) keep working.

What maps:
  metadata (__id__, __name__, ...)        -> plugin = { ... }
  on_plugin_load                          -> runs when the plugin loads
  on_send_message_hook + HookResult        -> nano.on_send
  BulletinHelper.show_*                    -> nano.toast
  send_text / send_message                 -> nano.send
  self.logger.* / self.log / log           -> nano.log
  get_setting / set_setting + create_settings
                                           -> plugin.settings (a settings page)
  add_menu_item (message context menu)     -> nano.menu.message
  copy_to_clipboard                        -> nano.copy
  json.dumps / json.loads                  -> nano.json
  on_plugin_unload                         -> nano.on_unload
  run_on_ui_thread / run_on_queue          -> called right away

Everything that needs Android, Java or raw Telegram requests
(add_hook, pre_request_hook, java imports, ...) can't run on the desktop:
such places become `-- TODO` comments and are listed as warnings.

Usage: extera2nano.py input.plugin [-o output.nano]
"""

import ast
import sys

KNOWN_MODULES = {
    "base_plugin", "ui.settings", "ui.bulletin", "client_utils",
    "android_utils", "typing", "re", "json", "random", "time", "datetime",
    "math",
}
ANDROID_MODULES = ("java", "org", "android", "com", "hook_utils", "ui.alert",
                   "file_utils", "markdown_utils")
SETTING_KINDS = {
    "Header": ["text"],
    "Divider": ["text"],
    "Switch": ["key", "text", "default", "subtext", "icon", "on_change"],
    "Selector": ["key", "text", "default", "items", "icon", "on_change"],
    "Input": ["key", "text", "default", "subtext", "icon", "on_change"],
    "Text": ["text", "subtext", "icon", "on_click"],
    "MenuItemData": ["menu_type", "text", "on_click"],
    "EditText": ["key", "hint", "default"],
}
LUA_KEYWORDS = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function",
    "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then",
    "true", "until", "while",
}

RUNTIME = r'''
-- ===== Python compatibility runtime (made by extera2nano) =====
local py = {}
local LIST, DICT = {}, {}
function py.list(t) return setmetatable(t or {}, { __py = LIST }) end
function py.dict(t) return setmetatable(t or {}, { __py = DICT }) end
local function kind(v)
  local mt = getmetatable(v)
  return mt and mt.__py
end
function py.str(v)
  if v == nil then return "None" end
  if v == true then return "True" end
  if v == false then return "False" end
  if math.type and math.type(v) == "float" and v == math.floor(v) then
    return string.format("%.1f", v)
  end
  if type(v) == "table" then
    local parts = {}
    if kind(v) == DICT then
      for k, x in pairs(v) do parts[#parts + 1] = py.repr(k) .. ": " .. py.repr(x) end
      return "{" .. table.concat(parts, ", ") .. "}"
    end
    for _, x in ipairs(v) do parts[#parts + 1] = py.repr(x) end
    return "[" .. table.concat(parts, ", ") .. "]"
  end
  return tostring(v)
end
function py.repr(v)
  if type(v) == "string" then return "'" .. v .. "'" end
  return py.str(v)
end
function py.int(v, base)
  if type(v) == "string" then
    local n = tonumber((v:gsub("^%s+", ""):gsub("%s+$", "")), base or 10)
    if n == nil then error("ValueError: invalid literal for int(): " .. v) end
    return math.tointeger(n) or math.floor(n)
  end
  if type(v) == "boolean" then return v and 1 or 0 end
  return math.tointeger(v) or (v >= 0 and math.floor(v) or math.ceil(v))
end
function py.float(v) return tonumber(v) + 0.0 end
function py.bool(v)
  if v == nil or v == false or v == 0 or v == "" then return false end
  if type(v) == "table" and next(v) == nil then return false end
  return true
end
function py.len(v)
  if type(v) == "string" then return utf8.len(v) or #v end
  if kind(v) == DICT then local n = 0 for _ in pairs(v) do n = n + 1 end return n end
  return #v
end
function py.add(a, b)
  if type(a) == "string" or type(b) == "string" then return py.str(a) .. py.str(b) end
  if type(a) == "table" and type(b) == "table" then
    local r = py.list({})
    for _, x in ipairs(a) do r[#r + 1] = x end
    for _, x in ipairs(b) do r[#r + 1] = x end
    return r
  end
  return a + b
end
function py.mul(a, b)
  if type(a) == "string" then return string.rep(a, b) end
  if type(b) == "string" then return string.rep(b, a) end
  return a * b
end
function py.mod(a, b)
  if type(a) == "string" then
    local args = (type(b) == "table" and kind(b) ~= DICT) and b or { b }
    local i = 0
    return (a:gsub("%%([%d%.]*[sdfr%%])", function(spec)
      if spec == "%" then return "%" end
      i = i + 1
      local v = args[i]
      if spec:sub(-1) == "s" or spec:sub(-1) == "r" then return py.str(v) end
      return string.format("%" .. spec, v)
    end))
  end
  return a % b
end
local function chars(s)
  local r = {}
  for _, c in utf8.codes(s) do r[#r + 1] = utf8.char(c) end
  return r
end
local function index(n, i, len)
  if i < 0 then i = len + i end
  return i
end
function py.idx(t, k)
  if type(t) == "string" then
    local c = chars(t)
    return c[index(0, k, #c) + 1]
  end
  if kind(t) == DICT or type(k) ~= "number" then return t[k] end
  return t[index(0, k, #t) + 1]
end
function py.setidx(t, k, v)
  if kind(t) == DICT or type(k) ~= "number" then t[k] = v return end
  t[index(0, k, #t) + 1] = v
end
function py.slice(t, a, b)
  local items = type(t) == "string" and chars(t) or t
  local n = #items
  a = a and index(0, a, n) or 0
  b = b and index(0, b, n) or n
  if a < 0 then a = 0 end
  if b > n then b = n end
  local r = {}
  for i = a + 1, b do r[#r + 1] = items[i] end
  if type(t) == "string" then return table.concat(r) end
  return py.list(r)
end
function py.contains(c, x)
  if type(c) == "string" then return c:find(x, 1, true) ~= nil end
  if kind(c) == DICT then return c[x] ~= nil end
  for _, v in ipairs(c) do if v == x then return true end end
  return false
end
function py.iter(v)
  if type(v) == "string" then v = chars(v)
  elseif kind(v) == DICT then
    local keys = {}
    for k in pairs(v) do keys[#keys + 1] = k end
    v = keys
  end
  local i = 0
  return function() i = i + 1 if v[i] ~= nil then return v[i] end end
end
function py.range(a, b, s)
  if b == nil then a, b = 0, a end
  s = s or 1
  local r = py.list({})
  if s > 0 then for i = a, b - 1, s do r[#r + 1] = i end
  else for i = a, b + 1, s do r[#r + 1] = i end end
  return r
end
function py.enumerate(v, start)
  local r = py.list({})
  local i = start or 0
  for x in py.iter(v) do r[#r + 1] = py.list({ i, x }) i = i + 1 end
  return r
end
local function plain(s) return (s:gsub("[%^%$%(%)%%%.%[%]%*%+%-%?]", "%%%0")) end
local function strip(s, c)
  local set = c and ("[" .. plain(c) .. "]") or "%s"
  return s:gsub("^" .. set .. "+", ""):gsub(set .. "+$", "")
end
function py.format(s, args, kwargs)
  local i = 0
  return (s:gsub("{{", "\1"):gsub("}}", "\2"):gsub("{([^}]*)}", function(name)
    local key, spec = name:match("^([^:!]*)[:!]?(.*)$")
    local v
    if key == "" then i = i + 1 v = args[i]
    elseif tonumber(key) then v = args[tonumber(key) + 1]
    else v = kwargs[key] end
    if spec:match("^%.%d+f$") then return string.format("%" .. spec, v) end
    return py.str(v)
  end):gsub("\1", "{"):gsub("\2", "}"))
end
local str_methods = {
  startswith = function(s, p) if type(p) == "table" then for _, x in ipairs(p) do if s:sub(1, #x) == x then return true end end return false end return s:sub(1, #p) == p end,
  endswith = function(s, p) return p == "" or s:sub(-#p) == p end,
  strip = function(s, c) return (strip(s, c)) end,
  lstrip = function(s, c) local set = c and ("[" .. plain(c) .. "]") or "%s" return (s:gsub("^" .. set .. "+", "")) end,
  rstrip = function(s, c) local set = c and ("[" .. plain(c) .. "]") or "%s" return (s:gsub(set .. "+$", "")) end,
  lower = function(s) return utf8 and s:lower() end,
  upper = function(s) return s:upper() end,
  capitalize = function(s) return s:sub(1, 1):upper() .. s:sub(2):lower() end,
  title = function(s) return (s:gsub("(%a)([%w']*)", function(a, b) return a:upper() .. b:lower() end)) end,
  replace = function(s, a, b) return (s:gsub(plain(a), (b:gsub("%%", "%%%%")))) end,
  find = function(s, x) local i = s:find(x, 1, true) return i and (i - 1) or -1 end,
  index = function(s, x) local i = s:find(x, 1, true) if not i then error("ValueError: substring not found") end return i - 1 end,
  count = function(s, x) local n = 0 for _ in s:gmatch(plain(x)) do n = n + 1 end return n end,
  isdigit = function(s) return s ~= "" and s:match("^%d+$") ~= nil end,
  isalpha = function(s) return s ~= "" and s:match("^%a+$") ~= nil end,
  isspace = function(s) return s ~= "" and s:match("^%s+$") ~= nil end,
  join = function(s, items) local r = {} for x in py.iter(items) do r[#r + 1] = py.str(x) end return table.concat(r, s) end,
  format = function(s, ...) return py.format(s, { ... }, {}) end,
  split = function(s, sep, max)
    local r = py.list({})
    max = max or -1
    if sep == nil then
      for w in s:gmatch("%S+") do
        if max >= 0 and #r == max then
          local rest = s:match("^%s*" .. ("%S+%s+"):rep(max) .. "(.-)%s*$")
          r[#r + 1] = rest
          return r
        end
        r[#r + 1] = w
      end
      return r
    end
    local start = 1
    while true do
      local i, j = s:find(sep, start, true)
      if not i or (max >= 0 and #r == max) then r[#r + 1] = s:sub(start) return r end
      r[#r + 1] = s:sub(start, i - 1)
      start = j + 1
    end
  end,
}
str_methods.splitlines = function(s) return str_methods.split(s, "\n") end
local list_methods = {
  append = function(t, x) t[#t + 1] = x end,
  extend = function(t, xs) for x in py.iter(xs) do t[#t + 1] = x end end,
  insert = function(t, i, x) table.insert(t, math.min(i, #t) + 1, x) end,
  pop = function(t, i) if i == nil then return table.remove(t) end return table.remove(t, index(0, i, #t) + 1) end,
  remove = function(t, x) for i, v in ipairs(t) do if v == x then table.remove(t, i) return end end end,
  index = function(t, x) for i, v in ipairs(t) do if v == x then return i - 1 end end error("ValueError: not in list") end,
  count = function(t, x) local n = 0 for _, v in ipairs(t) do if v == x then n = n + 1 end end return n end,
  reverse = function(t) local n = #t for i = 1, n // 2 do t[i], t[n - i + 1] = t[n - i + 1], t[i] end end,
  sort = function(t) table.sort(t) end,
  copy = function(t) local r = py.list({}) for i, v in ipairs(t) do r[i] = v end return r end,
  clear = function(t) for i = #t, 1, -1 do t[i] = nil end end,
}
local dict_methods = {
  get = function(t, k, d) local v = t[k] if v == nil then return d end return v end,
  keys = function(t) local r = py.list({}) for k in pairs(t) do r[#r + 1] = k end return r end,
  values = function(t) local r = py.list({}) for _, v in pairs(t) do r[#r + 1] = v end return r end,
  items = function(t) local r = py.list({}) for k, v in pairs(t) do r[#r + 1] = py.list({ k, v }) end return r end,
  pop = function(t, k, d) local v = t[k] t[k] = nil if v == nil then return d end return v end,
  update = function(t, o) for k, v in pairs(o) do t[k] = v end end,
  setdefault = function(t, k, d) if t[k] == nil then t[k] = d end return t[k] end,
  copy = function(t) local r = py.dict({}) for k, v in pairs(t) do r[k] = v end return r end,
  clear = function(t) for k in pairs(t) do t[k] = nil end end,
}
function py.call(obj, name, ...)
  if type(obj) == "string" then
    local f = str_methods[name]
    if f then return f(obj, ...) end
  elseif type(obj) == "table" then
    local f = rawget(obj, name)
    if f ~= nil then return f(...) end
    local methods = kind(obj) == DICT and dict_methods or kind(obj) == LIST and list_methods or nil
    if methods and methods[name] then return methods[name](obj, ...) end
    if obj[name] ~= nil then return obj[name](obj, ...) end
  end
  error("'" .. type(obj) .. "' has no method '" .. name .. "' on the desktop")
end
function py.sorted(v, reverse)
  local r = py.list({})
  for x in py.iter(v) do r[#r + 1] = x end
  table.sort(r, reverse and function(a, b) return a > b end or nil)
  return r
end
function py.isinstance(v, t)
  if t == "str" then return type(v) == "string" end
  if t == "int" then return math.type(v) == "integer" end
  if t == "float" then return type(v) == "number" end
  if t == "bool" then return type(v) == "boolean" end
  if t == "list" then return kind(v) == LIST end
  if t == "dict" then return kind(v) == DICT end
  return false
end
function py.getattr(o, k, d) if type(o) ~= "table" or o[k] == nil then return d end return o[k] end
function py.unsupported(what)
  nano.log("not available on the desktop: " .. what)
  return setmetatable({}, { __index = function() return function() end end, __call = function() end })
end

-- exteraGram API on top of nanoGram
local PLUGIN_ID = plugin.id
local defaults = {}
local function decode(v)
  if v == nil then return nil end
  local t, x = v:sub(1, 2), v:sub(3)
  if t == "b:" then return x == "true" end
  if t == "n:" then return math.tointeger(tonumber(x)) or tonumber(x) end
  if t == "s:" then return x end
  return v
end
local function encode(v)
  if type(v) == "boolean" then return "b:" .. tostring(v) end
  if type(v) == "number" then return "n:" .. tostring(v) end
  return "s:" .. py.str(v)
end
local HookStrategy = { DEFAULT = "DEFAULT", CANCEL = "CANCEL", MODIFY = "MODIFY", MODIFY_FINAL = "MODIFY_FINAL" }
local function HookResult(t) t = t or {} t.strategy = t.strategy or "DEFAULT" return t end
local BulletinHelper = {}
for _, name in ipairs({ "show_info", "show_error", "show_success", "show_simple", "show_two_line", "show_with_button", "show_undo" }) do
  BulletinHelper[name] = function(text, second) nano.toast(type(second) == "string" and (text .. "\n" .. second) or py.str(text)) end
end
BulletinHelper.show_copied_to_clipboard = function() nano.toast("Скопировано") end
BulletinHelper.DURATION_SHORT, BulletinHelper.DURATION_LONG, BulletinHelper.DURATION_PROLONG = 1500, 2750, 5000
local function log(...) nano.log(...) end
local function send_text(peer, text) nano.send(peer, py.str(text)) end
local function send_message(p) nano.send(p.peer, py.str(p.message or p.caption or "")) end
local function run_on_ui_thread(f) f() end
local function run_on_queue(f) f() end
local PLUGINS_QUEUE, GLOBAL_QUEUE = "pluginsQueue", "globalQueue"
local function copy_to_clipboard(text) nano.copy(py.str(text)) return true end
local MenuItemType = {
  MESSAGE_CONTEXT_MENU = "MESSAGE_CONTEXT_MENU", DRAWER_MENU = "DRAWER_MENU",
  CHAT_ACTION_MENU = "CHAT_ACTION_MENU", PROFILE_ACTION_MENU = "PROFILE_ACTION_MENU",
}
local function MenuItemData(t) return t or {} end
local setting_rows = {}
local function setting_kind(kind) return function(t) t.kind = kind return t end end
local Header, Divider, Switch, Selector, Input, Text, EditText =
  setting_kind("Header"), setting_kind("Divider"), setting_kind("Switch"), setting_kind("Selector"),
  setting_kind("Input"), setting_kind("Text"), setting_kind("EditText")

local BasePlugin = {}
BasePlugin.__index = BasePlugin
function BasePlugin:get_setting(key, default)
  local row = setting_rows[key]
  if row then
    local v = nano.settings.get(key)
    if row.kind == "Selector" then return (v or 1) - 1 end
    if v == nil or v == "" then
      if default ~= nil then return default end
      return row.default
    end
    return v
  end
  local v = decode(nano.storage.get(key))
  if v == nil then
    if default ~= nil then return default end
    return defaults[key]
  end
  return v
end
function BasePlugin:set_setting(key, value)
  local row = setting_rows[key]
  if row then
    if row.kind == "Selector" then nano.settings.set(key, tostring(math.tointeger((value or 0) + 1)))
    elseif row.kind == "Switch" then nano.settings.set(key, value and true or false)
    else nano.settings.set(key, py.str(value)) end
    return
  end
  nano.storage.set(key, value ~= nil and encode(value) or nil)
end
function BasePlugin:add_menu_item(d)
  if d.menu_type == "MESSAGE_CONTEXT_MENU" then
    nano.menu.message(py.str(d.text or "?"), function(msg)
      if d.on_click then
        d.on_click(py.dict({ message = msg, text = msg.text, chat_id = msg.chat.id, message_id = msg.id }))
      end
    end)
  else
    nano.log("this menu is not available on the desktop: " .. py.str(d.menu_type))
  end
end
function BasePlugin:log(...) nano.log(...) end
function BasePlugin:add_on_send_message_hook() self.__send_hook = true end
function BasePlugin:add_hook(name) nano.log("hooks on Telegram requests are not available on the desktop: " .. py.str(name)) end
function BasePlugin:remove_hook() end
BasePlugin.logger = setmetatable({}, { __index = function() return function(...) nano.log(...) end end })
-- ===== end of runtime =====
'''


RUNTIME_NAMES = {
    "BasePlugin", "HookResult", "HookStrategy", "BulletinHelper", "log",
    "send_text", "send_message", "run_on_ui_thread", "run_on_queue",
    "copy_to_clipboard", "Header", "Divider", "Switch", "Selector", "Input",
    "Text", "EditText", "PLUGINS_QUEUE", "GLOBAL_QUEUE", "MenuItemData",
    "MenuItemType",
}


class Unsupported(Exception):
    pass


class Translator:
    def __init__(self, source):
        self.source = source
        self.lines = source.splitlines()
        self.warnings = []
        self.methods = set()
        self.class_name = None
        self.loop_labels = []
        self.label_counter = 0
        self.module_names = set()

    # ---------- helpers ----------

    def warn(self, node, text):
        line = getattr(node, "lineno", None)
        self.warnings.append((line, text))

    def original(self, node):
        try:
            return ast.get_source_segment(self.source, node) or ""
        except Exception:
            return ""

    def todo(self, node, why, indent):
        self.warn(node, why)
        out = [f"{indent}-- TODO ({why}):"]
        for line in self.original(node).splitlines():
            out.append(f"{indent}--   {line}")
        return out

    def name(self, n):
        return n + "_" if n in LUA_KEYWORDS else n

    # ---------- expressions ----------

    def expr(self, n):
        method = getattr(self, "e_" + type(n).__name__, None)
        if method is None:
            raise Unsupported(type(n).__name__)
        return method(n)

    def e_Constant(self, n):
        v = n.value
        if v is None:
            return "nil"
        if v is True:
            return "true"
        if v is False:
            return "false"
        if isinstance(v, str):
            return self.lua_string(v)
        if isinstance(v, (int, float)):
            return repr(v)
        raise Unsupported("constant " + type(v).__name__)

    def lua_string(self, s):
        out = ['"']
        for ch in s:
            if ch == "\\":
                out.append("\\\\")
            elif ch == '"':
                out.append('\\"')
            elif ch == "\n":
                out.append("\\n")
            elif ch == "\r":
                out.append("\\r")
            elif ch == "\t":
                out.append("\\t")
            elif ord(ch) < 32:
                out.append("\\%03d" % ord(ch))
            else:
                out.append(ch)
        out.append('"')
        return "".join(out)

    def e_JoinedStr(self, n):
        parts = []
        for v in n.values:
            if isinstance(v, ast.Constant):
                parts.append(self.lua_string(v.value))
            elif isinstance(v, ast.FormattedValue):
                inner = self.expr(v.value)
                spec = v.format_spec
                if spec is not None and isinstance(spec, ast.JoinedStr) and len(spec.values) == 1 \
                        and isinstance(spec.values[0], ast.Constant):
                    parts.append(f'string.format("%{spec.values[0].value}", {inner})')
                else:
                    parts.append(f"py.str({inner})")
        return "(" + " .. ".join(parts or ['""']) + ")"

    def e_Name(self, n):
        mapping = {"True": "true", "False": "false", "None": "nil"}
        if n.id in mapping:
            return mapping[n.id]
        return self.name(n.id)

    def e_List(self, n):
        return "py.list({" + ", ".join(self.expr(x) for x in n.elts) + "})"

    e_Tuple = e_List
    e_Set = e_List

    def e_Dict(self, n):
        items = []
        for k, v in zip(n.keys, n.values):
            if k is None:
                raise Unsupported("**dict")
            items.append(f"[{self.expr(k)}] = {self.expr(v)}")
        return "py.dict({" + ", ".join(items) + "})"

    def e_Attribute(self, n):
        value = n.value
        if isinstance(value, ast.Name) and value.id == "HookStrategy":
            return self.lua_string(n.attr)
        if isinstance(value, ast.Name) and value.id == "MenuItemType":
            return self.lua_string(n.attr)
        if isinstance(value, ast.Name) and value.id == "self" and n.attr in self.methods:
            # a bound method passed as a callback
            return f"function(...) return self:{self.name(n.attr)}(...) end"
        return f"{self.expr(value)}.{self.name(n.attr)}"

    def e_Subscript(self, n):
        target = self.expr(n.value)
        s = n.slice
        if isinstance(s, ast.Slice):
            if s.step is not None:
                raise Unsupported("slice step")
            lo = self.expr(s.lower) if s.lower else "nil"
            hi = self.expr(s.upper) if s.upper else "nil"
            return f"py.slice({target}, {lo}, {hi})"
        return f"py.idx({target}, {self.expr(s)})"

    def e_BinOp(self, n):
        a, b = self.expr(n.left), self.expr(n.right)
        op = type(n.op)
        if op is ast.Add:
            return f"py.add({a}, {b})"
        if op is ast.Mult:
            return f"py.mul({a}, {b})"
        if op is ast.Mod:
            return f"py.mod({a}, {b})"
        simple = {ast.Sub: "-", ast.Div: "/", ast.FloorDiv: "//", ast.Pow: "^",
                  ast.BitAnd: "&", ast.BitOr: "|", ast.BitXor: "~",
                  ast.LShift: "<<", ast.RShift: ">>"}
        if op in simple:
            return f"({a} {simple[op]} {b})"
        raise Unsupported("operator " + op.__name__)

    def e_UnaryOp(self, n):
        v = self.expr(n.operand)
        op = type(n.op)
        if op is ast.Not:
            return f"(not py.bool({v}))"
        if op is ast.USub:
            return f"(-{v})"
        if op is ast.UAdd:
            return v
        raise Unsupported("unary " + op.__name__)

    def e_BoolOp(self, n):
        op = " and " if isinstance(n.op, ast.And) else " or "
        return "(" + op.join(self.truthy(x) for x in n.values) + ")"

    def truthy(self, n):
        # Python's "or" returns values, Lua's too, but "" and 0 are truthy in Lua.
        if isinstance(n, (ast.Compare, ast.BoolOp)) or (
                isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.Not)):
            return self.expr(n)
        return self.expr(n)

    def e_Compare(self, n):
        parts = []
        left = n.left
        for op, right in zip(n.ops, n.comparators):
            a, b = self.expr(left), self.expr(right)
            t = type(op)
            if t is ast.In:
                parts.append(f"py.contains({b}, {a})")
            elif t is ast.NotIn:
                parts.append(f"(not py.contains({b}, {a}))")
            elif t in (ast.Is, ast.Eq):
                parts.append(f"({a} == {b})")
            elif t in (ast.IsNot, ast.NotEq):
                parts.append(f"({a} ~= {b})")
            else:
                sym = {ast.Lt: "<", ast.LtE: "<=", ast.Gt: ">", ast.GtE: ">="}[t]
                parts.append(f"({a} {sym} {b})")
            left = right
        return parts[0] if len(parts) == 1 else "(" + " and ".join(parts) + ")"

    def e_IfExp(self, n):
        return (f"(function() if py.bool({self.expr(n.test)}) then return {self.expr(n.body)} "
                f"else return {self.expr(n.orelse)} end end)()")

    def e_Lambda(self, n):
        args = ", ".join(self.name(a.arg) for a in n.args.args)
        return f"function({args}) return {self.expr(n.body)} end"

    def e_ListComp(self, n):
        if len(n.generators) != 1:
            raise Unsupported("nested comprehension")
        g = n.generators[0]
        target = self.target_names(g.target)
        cond = " and ".join(f"py.bool({self.expr(c)})" for c in g.ifs) or "true"
        return (f"(function() local __r = py.list({{}}) for __v in py.iter({self.expr(g.iter)}) do "
                f"{self.unpack(target, '__v')} if {cond} then __r[#__r + 1] = {self.expr(n.elt)} end end "
                f"return __r end)()")

    def e_GeneratorExp(self, n):
        return self.e_ListComp(n)

    def unpack(self, names, value):
        if len(names) == 1:
            return f"local {names[0]} = {value}"
        return "local " + ", ".join(names) + " = " + ", ".join(
            f"{value}[{i + 1}]" for i in range(len(names)))

    def target_names(self, t):
        if isinstance(t, ast.Name):
            return [self.name(t.id)]
        if isinstance(t, ast.Tuple):
            return [self.name(x.id) for x in t.elts]
        raise Unsupported("loop target")

    def kwargs_table(self, keywords, positional=(), names=()):
        items = []
        for name, value in zip(names, positional):
            items.append(f"{name} = {self.expr(value)}")
        for k in keywords:
            if k.arg is None:
                raise Unsupported("**kwargs")
            items.append(f"{self.name(k.arg)} = {self.expr(k.value)}")
        return "{" + ", ".join(items) + "}"

    def e_Call(self, n):
        f = n.func
        args = [self.expr(a) for a in n.args if not isinstance(a, ast.Starred)]
        if any(isinstance(a, ast.Starred) for a in n.args):
            raise Unsupported("*args")
        if isinstance(f, ast.Name):
            fid = f.id
            if fid in SETTING_KINDS:
                return f"{fid}({self.kwargs_table(n.keywords, n.args, SETTING_KINDS[fid])})"
            if fid == "HookResult":
                return f"HookResult({self.kwargs_table(n.keywords)})"
            builtins = {
                "str": "py.str", "int": "py.int", "float": "py.float", "bool": "py.bool",
                "len": "py.len", "range": "py.range", "enumerate": "py.enumerate",
                "sorted": "py.sorted", "repr": "py.repr", "abs": "math.abs",
                "min": "math.min", "max": "math.max", "print": "nano.log",
            }
            if fid == "isinstance":
                t = n.args[1]
                tname = t.id if isinstance(t, ast.Name) else "?"
                return f"py.isinstance({args[0]}, {self.lua_string(tname)})"
            if fid == "getattr":
                return f"py.getattr({', '.join(args)})"
            if fid == "hasattr":
                return f"({args[0]}[{args[1]}] ~= nil)"
            if fid == "list":
                return f"py.slice({args[0]})" if args else "py.list({})"
            if fid == "dict":
                return "py.dict({})" if not args else f"dict_methods_copy({args[0]})"
            if fid == "round":
                return f"(math.floor({args[0]} + 0.5))" if len(args) == 1 else \
                    f"(math.floor({args[0]} * 10^{args[1]} + 0.5) / 10^{args[1]})"
            if fid == "send_text" and len(args) >= 2:
                return f"send_text({args[0]}, {args[1]})"
            if fid in builtins:
                return f"{builtins[fid]}({', '.join(args)})"
            if n.keywords:
                self.warn(n, f"named arguments of {fid}() were dropped")
            return f"{self.name(fid)}({', '.join(args)})"
        if isinstance(f, ast.Attribute):
            obj = f.value
            # self.method(...) inside the plugin class
            if isinstance(obj, ast.Name) and obj.id == "self":
                if n.keywords and f.attr not in ("set_setting", "get_setting"):
                    self.warn(n, f"named arguments of self.{f.attr}() were dropped")
                return f"self:{self.name(f.attr)}({', '.join(args)})"
            if isinstance(obj, ast.Attribute) and isinstance(obj.value, ast.Name) \
                    and obj.value.id == "self" and obj.attr == "logger":
                return f"nano.log({', '.join(args)})"
            if isinstance(obj, ast.Name) and obj.id in ("BulletinHelper", "math", "random", "json"):
                if obj.id == "random":
                    return self.random_call(f.attr, args, n)
                if obj.id == "json":
                    if f.attr in ("dumps", "dump"):
                        return f"nano.json.encode({args[0]})"
                    if f.attr in ("loads", "load"):
                        return f"nano.json.decode({args[0]})"
                    raise Unsupported("json." + f.attr)
                return f"{obj.id}.{f.attr}({', '.join(args)})"
            if f.attr == "format" and isinstance(obj, (ast.Constant, ast.Name, ast.Attribute, ast.Call)):
                kw = self.kwargs_table(n.keywords)
                return f"py.format({self.expr(obj)}, {{{', '.join(args)}}}, {kw})"
            if n.keywords:
                self.warn(n, f"named arguments of .{f.attr}() were dropped")
            rest = "".join(", " + a for a in args)
            return f"py.call({self.expr(obj)}, {self.lua_string(f.attr)}{rest})"
        raise Unsupported("call")

    def random_call(self, name, args, n):
        if name == "choice":
            return f"py.idx({args[0]}, math.random(0, py.len({args[0]}) - 1))"
        if name == "randint":
            return f"math.random({args[0]}, {args[1]})"
        if name == "random":
            return "math.random()"
        raise Unsupported("random." + name)

    # ---------- statements ----------

    def block(self, body, indent):
        out = []
        for s in body:
            out.extend(self.stmt(s, indent))
        return out

    def stmt(self, s, indent):
        method = getattr(self, "s_" + type(s).__name__, None)
        try:
            if method is None:
                raise Unsupported(type(s).__name__)
            return method(s, indent)
        except Unsupported as e:
            return self.todo(s, f"can't port {e}", indent)

    def s_Expr(self, s, indent):
        if isinstance(s.value, ast.Constant) and isinstance(s.value.value, str):
            return [f"{indent}-- " + line for line in s.value.value.strip().splitlines()]
        e = self.expr(s.value)
        if not isinstance(s.value, ast.Call):
            return [f"{indent}local _ = {e}"]
        return [f"{indent}{e}"]

    def s_Pass(self, s, indent):
        return []

    def assign_target(self, t, value, indent, declare):
        if isinstance(t, ast.Name):
            name = self.name(t.id)
            if declare and name not in self.declared[-1]:
                self.declared[-1].add(name)
                return [f"{indent}local {name} = {value}"]
            return [f"{indent}{name} = {value}"]
        if isinstance(t, ast.Attribute):
            return [f"{indent}{self.expr(t.value)}.{self.name(t.attr)} = {value}"]
        if isinstance(t, ast.Subscript):
            if isinstance(t.slice, ast.Slice):
                raise Unsupported("slice assignment")
            return [f"{indent}py.setidx({self.expr(t.value)}, {self.expr(t.slice)}, {value})"]
        if isinstance(t, ast.Tuple):
            out = [f"{indent}local __t = {value}"]
            for i, x in enumerate(t.elts):
                out.extend(self.assign_target(x, f"__t[{i + 1}]", indent, declare))
            return out
        raise Unsupported("assignment target")

    def s_Assign(self, s, indent):
        value = self.expr(s.value)
        out = []
        for t in s.targets:
            out.extend(self.assign_target(t, value, indent, True))
        return out

    def s_AnnAssign(self, s, indent):
        if s.value is None:
            return []
        return self.assign_target(s.target, self.expr(s.value), indent, True)

    def s_AugAssign(self, s, indent):
        target = s.target
        current = self.expr(target)
        fake = ast.BinOp(left=target, op=s.op, right=s.value)
        return self.assign_target(target, self.expr(fake), indent, False)

    def s_Return(self, s, indent):
        if s.value is None:
            return [f"{indent}do return end"]
        return [f"{indent}do return {self.expr(s.value)} end"]

    def s_If(self, s, indent):
        out = [f"{indent}if py.bool({self.expr(s.test)}) then"]
        out += self.block(s.body, indent + "  ")
        orelse = s.orelse
        while orelse:
            if len(orelse) == 1 and isinstance(orelse[0], ast.If):
                e = orelse[0]
                out.append(f"{indent}elseif py.bool({self.expr(e.test)}) then")
                out += self.block(e.body, indent + "  ")
                orelse = e.orelse
            else:
                out.append(f"{indent}else")
                out += self.block(orelse, indent + "  ")
                break
        out.append(f"{indent}end")
        return out

    def loop(self, head, body, indent, setup=None):
        self.label_counter += 1
        label = f"continue_{self.label_counter}"
        self.loop_labels.append(label)
        inner = self.block(body, indent + "  ")
        self.loop_labels.pop()
        out = [head]
        if setup:
            out.append(indent + "  " + setup)
        out += inner
        if any(f"goto {label}" in line for line in inner):
            out.append(f"{indent}  ::{label}::")
        out.append(f"{indent}end")
        return out

    def s_For(self, s, indent):
        if s.orelse:
            raise Unsupported("for/else")
        names = self.target_names(s.target)
        if len(names) == 1:
            return self.loop(f"{indent}for {names[0]} in py.iter({self.expr(s.iter)}) do",
                             s.body, indent)
        return self.loop(f"{indent}for __v in py.iter({self.expr(s.iter)}) do", s.body, indent,
                         self.unpack(names, "__v"))

    def s_While(self, s, indent):
        if s.orelse:
            raise Unsupported("while/else")
        return self.loop(f"{indent}while py.bool({self.expr(s.test)}) do", s.body, indent)

    def s_Break(self, s, indent):
        return [f"{indent}break"]

    def s_Continue(self, s, indent):
        return [f"{indent}goto {self.loop_labels[-1]}"]

    def s_Try(self, s, indent):
        out = [f"{indent}do",
               f"{indent}  local __ok, __res = pcall(function()"]
        out += self.block(s.body, indent + "    ")
        out.append(f"{indent}  end)")
        out.append(f"{indent}  if __ok then")
        out.append(f"{indent}    if __res ~= nil then return __res end")
        out += self.block(s.orelse, indent + "    ")
        if s.handlers:
            out.append(f"{indent}  else")
            h = s.handlers[0]
            if h.name:
                out.append(f"{indent}    local {self.name(h.name)} = __res")
            out += self.block(h.body, indent + "    ")
        out.append(f"{indent}  end")
        out += self.block(s.finalbody, indent + "  ")
        out.append(f"{indent}end")
        return out

    def s_Raise(self, s, indent):
        return [f"{indent}error({self.expr(s.exc) if s.exc else 'nil'})"]

    def s_Assert(self, s, indent):
        return [f"{indent}assert(py.bool({self.expr(s.test)}))"]

    def s_Delete(self, s, indent):
        out = []
        for t in s.targets:
            if isinstance(t, ast.Subscript):
                out.append(f"{indent}py.setidx({self.expr(t.value)}, {self.expr(t.slice)}, nil)")
            else:
                raise Unsupported("del")
        return out

    def s_Global(self, s, indent):
        return []

    s_Nonlocal = s_Global

    def function(self, f, indent, prefix):
        args = [self.name(a.arg) for a in f.args.args]
        if prefix.endswith(":") and args and args[0] == "self":
            args = args[1:]
        defaults = f.args.defaults
        out = [f"{indent}function {prefix}{self.name(f.name)}({', '.join(args)})"]
        self.declared.append(set(args) | {"self"})
        offset = len(args) - len(defaults)
        for i, d in enumerate(defaults):
            name = args[offset + i]
            out.append(f"{indent}  if {name} == nil then {name} = {self.expr(d)} end")
        out += self.block(f.body, indent + "  ")
        self.declared.pop()
        out.append(f"{indent}end")
        return out

    def s_FunctionDef(self, s, indent):
        if indent == "":
            return [f"local {self.name(s.name)}"] + [
                line.replace(f"function {self.name(s.name)}(", f"{self.name(s.name)} = function(", 1)
                if i == 0 else line
                for i, line in enumerate(self.function(s, "", ""))]
        out = [f"{indent}local {self.name(s.name)}"]
        body = self.function(s, indent, "")
        body[0] = body[0].replace(f"function {self.name(s.name)}(", f"{self.name(s.name)} = function(", 1)
        return out + body

    def s_Import(self, s, indent):
        out = []
        for alias in s.names:
            if alias.name.split(".")[0] in ("re", "json", "datetime", "time", "math", "random", "typing"):
                if alias.name in ("random", "math"):
                    continue
                self.warn(s, f"module {alias.name} is only partly available")
                continue
            self.warn(s, f"module {alias.name} is not available on the desktop")
            out.append(f'{indent}local {self.name((alias.asname or alias.name).split(".")[0])} = '
                       f'py.unsupported("{alias.name}")')
        return out

    def s_ImportFrom(self, s, indent):
        module = s.module or ""
        if module in KNOWN_MODULES:
            out = []
            for alias in s.names:
                if alias.name not in RUNTIME_NAMES and module not in ("typing",):
                    self.warn(s, f"{module}.{alias.name} is not available on the desktop")
                    out.append(f'{indent}local {self.name(alias.asname or alias.name)} = '
                               f'py.unsupported("{module}.{alias.name}")')
                elif alias.asname:
                    out.append(f"{indent}local {self.name(alias.asname)} = {alias.name}")
            return out
        out = []
        if module.split(".")[0] in ANDROID_MODULES or True:
            self.warn(s, f"{module} is Android-only, the plugin may not work fully")
            for alias in s.names:
                name = self.name(alias.asname or alias.name)
                out.append(f'{indent}local {name} = py.unsupported("{module}.{alias.name}")')
        return out

    def s_ClassDef(self, s, indent):
        bases = [b.id for b in s.bases if isinstance(b, ast.Name)]
        if "BasePlugin" not in bases:
            raise Unsupported("class " + s.name)
        self.class_name = self.name(s.name)
        cls = self.class_name
        out = [f"local {cls} = setmetatable({{}}, {{ __index = BasePlugin }})",
               f"{cls}.__index = {cls}"]
        self.methods.update(i.name for i in s.body if isinstance(i, ast.FunctionDef))
        for item in s.body:
            if isinstance(item, ast.FunctionDef):
                if item.name in ("pre_request_hook", "post_request_hook", "on_update_hook",
                                 "on_updates_hook"):
                    out += self.todo(item, f"{item.name}: hooks on Telegram requests and "
                                           f"updates are not available on the desktop", "")
                    continue
                out += self.function(item, "", f"{cls}:")
            elif isinstance(item, ast.Assign):
                for t in item.targets:
                    if isinstance(t, ast.Name):
                        out.append(f"{cls}.{self.name(t.id)} = {self.expr(item.value)}")
            elif isinstance(item, ast.Expr) and isinstance(item.value, ast.Constant):
                continue
            elif not isinstance(item, ast.Pass):
                out += self.todo(item, "class body statement", "")
        return out

    # ---------- whole file ----------

    def metadata(self, tree):
        meta = {}
        for s in tree.body:
            if isinstance(s, ast.Assign) and len(s.targets) == 1 and isinstance(s.targets[0], ast.Name):
                name = s.targets[0].id
                if name.startswith("__") and name.endswith("__"):
                    try:
                        meta[name.strip("_")] = ast.literal_eval(s.value)
                    except Exception:
                        pass
        return meta

    def translate(self):
        tree = ast.parse(self.source)
        meta = self.metadata(tree)
        plugin_id = str(meta.get("id") or "extera_plugin")
        self.declared = [set()]

        body = []
        for s in tree.body:
            if isinstance(s, ast.Assign) and len(s.targets) == 1 and isinstance(s.targets[0], ast.Name) \
                    and s.targets[0].id.startswith("__") and s.targets[0].id.endswith("__"):
                continue
            body.extend(self.stmt(s, ""))

        out = []
        out.append(f"-- Ported from the exteraGram plugin \"{meta.get('name', plugin_id)}\" by extera2nano.")
        out.append("-- Plugins for exteraGram are made for Android; parts that need Android")
        out.append("-- can't work in nanoGram and are marked TODO below.")
        out.append("")
        out.append("plugin = {")
        out.append(f"  id = {self.lua_string(plugin_id)},")
        out.append(f"  name = {self.lua_string(str(meta.get('name', plugin_id)))},")
        if meta.get("description"):
            out.append(f"  description = {self.lua_string(str(meta['description']))},")
        out.append(f"  version = {self.lua_string(str(meta.get('version', '1.0')))},")
        out.append('  icon = "🧩",')
        if meta.get("author"):
            out.append(f"  author = {self.lua_string(str(meta['author']))},")
        out.append("}")
        out.append(RUNTIME)
        out.extend(body)
        out.append("")
        out.extend(self.startup(plugin_id))

        warnings = sorted(set(self.warnings), key=lambda x: (x[0] or 0, x[1]))
        if warnings:
            header = ["", "-- Porting notes:"]
            for line, text in warnings:
                header.append(f"--   line {line}: {text}" if line else f"--   {text}")
            out[3:3] = header
        return "\n".join(out) + "\n", warnings, meta

    def startup(self, plugin_id):
        cls = self.class_name
        if not cls:
            return []
        out = [
            "-- ===== start the plugin =====",
            f"local self = setmetatable({{}}, {cls})",
        ]
        if "create_settings" in self.methods:
            out += [
                "do",
                "  local ok, rows = pcall(function() return self:create_settings() end)",
                "  if ok and type(rows) == 'table' then",
                "    local list = {}",
                "    for _, row in ipairs(rows) do",
                "      local k = row.kind",
                "      local title = py.str(row.text or row.hint or row.key or '')",
                "      local change = row.on_change",
                "      if k == 'Header' then",
                "        list[#list + 1] = { type = 'header', title = title }",
                "      elseif k == 'Divider' then",
                "        if row.text then list[#list + 1] = { type = 'text', title = title } end",
                "      elseif k == 'Text' then",
                "        local click = row.on_click",
                "        list[#list + 1] = { type = click and 'button' or 'text', title = title,",
                "          on_click = click and function() click(nil) end or nil }",
                "      elseif k == 'Switch' and row.key then",
                "        setting_rows[row.key] = row",
                "        list[#list + 1] = { type = 'switch', key = row.key, title = title,",
                "          default = row.default and true or false,",
                "          on_change = change and function(v) change(v) end or nil }",
                "      elseif k == 'Selector' and row.key then",
                "        setting_rows[row.key] = row",
                "        local options = {}",
                "        for _, item in ipairs(row.items or {}) do options[#options + 1] = py.str(item) end",
                "        list[#list + 1] = { type = 'choice', key = row.key, title = title, options = options,",
                "          default = math.tointeger((row.default or 0) + 1),",
                "          on_change = change and function(v) change(v - 1) end or nil }",
                "      elseif (k == 'Input' or k == 'EditText') and row.key then",
                "        setting_rows[row.key] = row",
                "        list[#list + 1] = { type = 'input', key = row.key, title = title,",
                "          subtitle = row.subtext and py.str(row.subtext) or nil,",
                "          default = row.default ~= nil and py.str(row.default) or '',",
                "          on_change = change and function(v) change(v) end or nil }",
                "      end",
                "    end",
                "    plugin.settings = list",
                "  end",
                "end",
            ]
        if "on_plugin_load" in self.methods:
            out.append("self:on_plugin_load()")
        if "on_plugin_unload" in self.methods:
            out.append("nano.on_unload(function() self:on_plugin_unload() end)")
        if "on_send_message_hook" in self.methods:
            out += [
                "nano.on_send(function(text, chat)",
                "  if not self.__send_hook then return nil end",
                "  local params = { message = text, peer = chat.id }",
                "  local result = self:on_send_message_hook(0, params)",
                "  if result == nil or result.strategy == 'DEFAULT' then return nil end",
                "  if result.strategy == 'CANCEL' then return false end",
                "  return py.str((result.params or params).message)",
                "end)",
            ]
        return out


def port(source):
    return Translator(source).translate()


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    path = sys.argv[1]
    out_path = None
    if "-o" in sys.argv:
        out_path = sys.argv[sys.argv.index("-o") + 1]
    with open(path, encoding="utf-8") as f:
        source = f.read()
    result, warnings, meta = port(source)
    if not out_path:
        base = path.rsplit("/", 1)[-1].rsplit(".", 1)[0]
        out_path = (path.rsplit("/", 1)[0] + "/" if "/" in path else "") + base + ".nano"
    with open(out_path, "w", encoding="utf-8") as f:
        f.write(result)
    print(f"{path} -> {out_path}")
    for line, text in sorted(set(warnings), key=lambda x: (x[0] or 0, x[1])):
        print(f"  line {line}: {text}" if line else f"  {text}")


if __name__ == "__main__":
    main()
