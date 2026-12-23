-- Runs last in txAdmin's `monitor` resource (txadmin.rs). txAdmin's own game scripts are not sent to the players, so
-- what it would tell them there goes to their chat, through the same calls: its settings that hide a message still do.
if not TX_SERVER_MODE then return end

local LINE = 140          -- the chat cuts a line at 150 characters
local REMIND_MS = 15000   -- after joining, for a warning given while the player was away: once they can read it

local function say(target, title, text)
    local line = ''
    local function flush()
        if line ~= '' then TriggerClientEvent('chat:addMessage', target, { args = { title, line } }) end
        line = ''
    end
    for word in tostring(text):gsub('\r?\n', ' '):gmatch('%S+') do
        if line ~= '' and #line + #word >= LINE - #title then flush() end
        line = line == '' and word or line .. ' ' .. word
    end
    flush()
end

local warnings = {}       -- player -> the warning they have not accepted

local shown = {
    ['txcl:showAnnouncement'] = function(target, message, author) say(target, author, message) end,
    ['txcl:showDirectMessage'] = function(target, message, author) say(target, author .. ' (private)', message) end,
    ['txcl:showWarning'] = function(target, author, reason, action)
        warnings[tonumber(target)] = action
        say(target, 'WARNING', ('%s (by %s). Type /warnread to say that you read this.'):format(reason, author))
    end,
}

-- Only this resource's calls: each resource has its own globals.
local send = TriggerClientEvent
function TriggerClientEvent(name, target, ...)
    if shown[name] then return shown[name](target, ...) end
    if name:sub(1, 5) == 'txcl:' then return end   -- for the game scripts nobody has
    return send(name, target, ...)
end

-- One of txAdmin's net events, as if the player's game had sent it.
local function from(player, name, ...)
    __vimp_dispatch(name, msgpack.pack_args(...), player, false)
end

RegisterCommand('warnread', function(player)
    local action = warnings[player]
    if not action then return end
    warnings[player] = nil
    from(player, 'txsv:ackWarning', action)
    say(player, 'WARNING', 'Thank you: the admins see that you read it.')
end, false)

AddEventHandler('playerJoining', function()
    local player = tonumber(source)
    SetTimeout(REMIND_MS, function()
        if DoesPlayerExist(player) then from(player, 'txsv:startedWalking') end
    end)
end)

AddEventHandler('playerDropped', function() warnings[tonumber(source)] = nil end)
