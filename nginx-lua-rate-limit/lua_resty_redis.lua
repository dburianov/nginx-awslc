local lua_resty_redis = {}
lua_resty_redis.__index = lua_resty_redis

local redis = require "resty.redis"
local cjson = require "cjson"

local REDIS_HOST = os.getenv("REDIS_HOST") or "127.0.0.1"
local REDIS_PORT = tonumber(os.getenv("REDIS_PORT")) or 6379
local MAX_VAULT_FAILURES = tonumber(os.getenv("MAX_VAULT_FAILURES")) or 5
local BLOCK_DURATION = tonumber(os.getenv("BLOCK_DURATION")) or 300
local SYNC_INTERVAL = tonumber(os.getenv("SYNC_INTERVAL")) or 5
local WINDOW_SIZE = tonumber(os.getenv("WINDOW_SIZE")) or 60

local function get_redis_connection()
    local redis_instance = redis:new()
    redis_instance:set_timeout(1000) -- 1 second timeout

    local ok, err = redis_instance:connect(REDIS_HOST, REDIS_PORT)
    if not ok then
        ngx.log(ngx.ERR, "Failed to connect to Redis: ", err)
        return nil, err
    end

    return redis_instance
end

local function get_redis_key(ip)
    return "rate_limit:" .. ip
end

local function is_ip_blocked(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        ngx.log(ngx.ERR, "Cannot check block status: ", err)
        return false
    end

    local res, err = redis_instance:sismember("blocked_ips", ip)
    if not res then
        ngx.log(ngx.ERR, "Failed to check if IP is blocked: ", err)
        return false
    end

    -- Release redis connection back to pool
    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return res == 1
end

local function block_ip(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        ngx.log(ngx.ERR, "Cannot block IP: ", err)
        return false
    end

    -- Add IP to blocked set
    local res, err = redis_instance:sadd("blocked_ips", ip)
    if not res then
        ngx.log(ngx.ERR, "Failed to add IP to blocklist: ", err)
        return false
    end

    -- Set expiration on the IP's data
    local key = get_redis_key(ip)
    local res2, err2 = redis_instance:expire(key, BLOCK_DURATION)
    if not res2 then
        ngx.log(ngx.ERR, "Failed to set expiration on IP data: ", err2)
    end

    -- Set expiration on the blocked_ips set item
    local res3, err3 = redis_instance:expire("blocked_ips", BLOCK_DURATION)
    if not res3 then
        ngx.log(ngx.ERR, "Failed to set expiration on blocklist: ", err3)
    end

    -- Release redis connection back to pool
    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    ngx.log(ngx.WARN, "IP blocked: ", ip)
    return true
end

local function unblock_ip(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        ngx.log(ngx.ERR, "Cannot unblock IP: ", err)
        return false
    end

    local res, err = redis_instance:srem("blocked_ips", ip)
    if not res then
        ngx.log(ngx.ERR, "Failed to remove IP from blocklist: ", err)
        return false
    end

    local key = get_redis_key(ip)
    local res2, err2 = redis_instance:del(key)
    if not res2 then
        ngx.log(ngx.ERR, "Failed to delete IP data: ", err2)
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return true
end

local function get_vault_failures(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return 0
    end

    local key = get_redis_key(ip)
    local failures, err = redis_instance:hget(key, "vault_failures")
    
    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    if failures then
        return tonumber(failures) or 0
    end
    return 0
end

local function increment_vault_failures(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return false
    end

    local key = get_redis_key(ip)
    local res, err = redis_instance:hincrby(key, "vault_failures", 1)
    
    -- Set expiration if this is a new key
    if res == 1 then
        local exp, err2 = redis_instance:expire(key, BLOCK_DURATION)
        if not exp then
            ngx.log(ngx.ERR, "Failed to set expiration: ", err2)
        end
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return res
end

local function get_sync_timestamp()
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return nil
    end

    local res, err = redis_instance:get("sync_timestamp")
    if not res then
        ngx.log(ngx.ERR, "Failed to get sync timestamp: ", err)
        return nil
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return tonumber(res)
end

local function update_sync_timestamp()
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return false
    end

    local res, err = redis_instance:set("sync_timestamp", ngx.now())
    if not res then
        ngx.log(ngx.ERR, "Failed to update sync timestamp: ", err)
        return false
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return true
end

local function should_sync()
    local last_sync = get_sync_timestamp()
    if not last_sync then
        return true
    end

    local now = ngx.now()
    return (now - last_sync) >= SYNC_INTERVAL
end

local function reset_failures(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return false
    end

    local key = get_redis_key(ip)
    local res, err = redis_instance:hset(key, "vault_failures", 0)
    
    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return res
end

local function get_synced_blocklist()
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return {}
    end

    local res, err = redis_instance:smembers("blocked_ips")
    if not res then
        ngx.log(ngx.ERR, "Failed to get blocklist: ", err)
        return {}
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return res
end

local function sync_blocklist()
    if not should_sync() then
        return true
    end

    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        ngx.log(ngx.ERR, "Cannot sync blocklist: ", err)
        return false
    end

    -- Update sync timestamp
    local res, err = redis_instance:set("sync_timestamp", ngx.now())
    if not res then
        ngx.log(ngx.ERR, "Failed to update sync timestamp: ", err)
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return true
end

local function increment_request_count(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return false
    end

    local key = get_redis_key(ip)
    local res, err = redis_instance:hincrby(key, "request_count", 1)
    
    -- Set expiration if this is a new key
    if res == 1 then
        local exp, err2 = redis_instance:expire(key, WINDOW_SIZE)
        if not exp then
            ngx.log(ngx.ERR, "Failed to set expiration: ", err2)
        end
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return res
end

local function get_request_count(ip)
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return 0
    end

    local key = get_redis_key(ip)
    local count, err = redis_instance:hget(key, "request_count")
    
    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    if count then
        return tonumber(count) or 0
    end
    return 0
end

local function decrement_all_counts()
    local redis_instance, err = get_redis_connection()
    if not redis_instance then
        return false
    end

    -- Iterate through all keys and decrement
    local res, err = redis_instance:keys("rate_limit:*")
    if not res then
        ngx.log(ngx.ERR, "Failed to get keys: ", err)
        return false
    end

    for _, key in ipairs(res) do
        local count, err2 = redis_instance:hincrby(key, "request_count", -1)
        if not count then
            ngx.log(ngx.ERR, "Failed to decrement count for key: ", key, " ", err2)
        end
    end

    local ok, err = redis_instance:set_keepalive(0, 100)
    if not ok then
        ngx.log(ngx.ERR, "Failed to set keepalive: ", err)
    end

    return true
end

local function check_vault_path(uri)
    -- Match /vault/path/* pattern
    if string.match(uri, "^/vault/path(/.*)?$") then
        return true
    end
    return false
end

local function check_response_status(status)
    -- Check if status is not 2xx
    if status < 200 or status >= 300 then
        return true
    end
    return false
end

-- Expose functions
lua_resty_redis.is_ip_blocked = is_ip_blocked
lua_resty_redis.block_ip = block_ip
lua_resty_redis.unblock_ip = unblock_ip
lua_resty_redis.get_vault_failures = get_vault_failures
lua_resty_redis.increment_vault_failures = increment_vault_failures
lua_resty_redis.reset_failures = reset_failures
lua_resty_redis.get_sync_timestamp = get_sync_timestamp
lua_resty_redis.update_sync_timestamp = update_sync_timestamp
lua_resty_redis.should_sync = should_sync
lua_resty_redis.sync_blocklist = sync_blocklist
lua_resty_redis.increment_request_count = increment_request_count
lua_resty_redis.get_request_count = get_request_count
lua_resty_redis.decrement_all_counts = decrement_all_counts
lua_resty_redis.check_vault_path = check_vault_path
lua_resty_redis.check_response_status = check_response_status
lua_resty_redis.REDIS_HOST = REDIS_HOST
lua_resty_redis.REDIS_PORT = REDIS_PORT
lua_resty_redis.MAX_VAULT_FAILURES = MAX_VAULT_FAILURES
lua_resty_redis.BLOCK_DURATION = BLOCK_DURATION
lua_resty_redis.SYNC_INTERVAL = SYNC_INTERVAL
lua_resty_redis.WINDOW_SIZE = WINDOW_SIZE

return lua_resty_redis