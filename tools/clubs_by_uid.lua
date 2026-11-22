-- Cheat Engine Lua: loop over every club in a running fm.exe (FM24 24.2, Steam or Epic) and look up
-- teams by unique ID. Paste into Table > Show Cheat Table Lua Script, or run in a {$lua}
-- auto-assemble block, after setting LOOKUP and OUT_PATH below (or set them as globals and dofile()
-- this). Writes every club ("CLUB addr, short name, its team IDs"), then each lookup's result.
-- Layout: src/dll/game.h (TEAM_UNIQUE_ID, TEAM_CLUB, CLUB_TEAMS, CLUB_NAME_SHORT). A club has no
-- unique ID of its own that we know of, so the ID is a db::TEAM's.
-- shortcut: the RVA is the 24.2 builds'; the March 2024 build (1710868029) needs its own.

local LOOKUP = LOOKUP or {603} -- team unique IDs to look up (603 is Aston Villa's first team)
local OUT_PATH = OUT_PATH or os.getenv("TEMP") .. "\\clubs_by_uid.txt"

local base = getAddress("fm.exe")
local RVA_TEAM_VTABLE = 0x5A78848 -- db::TEAM
local MAX_NAME = 200

local out = assert(io.open(OUT_PATH, "w"))
local function say(...) out:write(string.format(...), "\n") end

local function vtableBytes(rva)
	local v, t = base + rva, {}
	for _ = 1, 8 do t[#t + 1] = string.format("%02X", v % 256); v = v // 256 end
	return table.concat(t, " ")
end

-- Every live TEAM points at its club (+0x30); the club's own team vector (+0x18) lists all its teams.
local clubs, seen, byUid = {}, {}, {}
local hits = AOBScan(vtableBytes(RVA_TEAM_VTABLE), "+W-C", fsmAligned, "8")
if hits then
	for i = 0, hits.Count - 1 do
		local club = readQword(tonumber(hits[i], 16) + 0x30)
		if club and club ~= 0 and not seen[club] then
			seen[club] = true
			clubs[#clubs + 1] = club
		end
	end
	hits.destroy()
end

-- CLUB +0xC8: a string object {u32 length, bytes}.
local function shortName(club)
	local s = readQword(club + 0xC8)
	local length = s and s ~= 0 and readInteger(s)
	if not length or length <= 0 or length > MAX_NAME then return "?" end
	return readString(s + 4, length) or "?"
end

for _, club in ipairs(clubs) do
	local ids = {}
	-- pcall: an unreadable vector (a stale club) reads as nil and must not abort the whole loop
	pcall(function()
		for t = readQword(club + 0x18), readQword(club + 0x20) - 8, 8 do
			local uid = readInteger(readQword(t) + 0x0C)
			ids[#ids + 1] = uid
			byUid[uid] = byUid[uid] or club
		end
	end)
	say("CLUB %X %s teams %s", club, shortName(club), table.concat(ids, ","))
end

say("")
for _, uid in ipairs(LOOKUP) do
	local club = byUid[uid]
	if club then say("team %d: CLUB %X %s", uid, club, shortName(club))
	else say("team %d: not found", uid) end
end
out:close()
print(string.format("%d clubs, results in %s", #clubs, OUT_PATH))
