local lua_resty_redis = require "resty.lua_resty_redis"

-- Configuration
local MAX_VAULT_FAILURES = lua_resty_redis.MAX_VAULT_FAILURES or 5
local BLOCK_DURATION = lua_resty_redis.BLOCK_DURATION or 300

-- Track requests in the current window for rate limiting
local current_window_requests = ngx.ctx.current_window_requests or 0

-- Get client IP
local function get_client_ip()
    local client_ip = ngx.var.remote_addr
    if not client_ip then
        return "unknown"
    end
    return client_ip
end

-- Main rate limiting function
local function check_rate_limit()
    local client_ip = get_client_ip()
    
    -- Check if IP is blocked
    if lua_resty_redis.is_ip_blocked(client_ip) then
        ngx.log(ngx.WARN, "Blocked IP attempting request: ", client_ip)
        ngx.exit(ngx.HTTP_FORBIDDEN)
        return false, "blocked"
    end

    -- Track request count for rate limiting (optional, can be removed if only blocking on vault failures)
    lua_resty_redis.increment_request_count(client_ip)

    return true
end

-- Check if request path matches /vault/path/*
local function is_vault_path()
    local uri = ngx.var.uri or ""
    return lua_resty_redis.check_vault_path(uri)
end

-- Handle response after it's sent
local function handle_response(status)
    local client_ip = get_client_ip()
    
    -- Only check vault paths
    if not is_vault_path() then
        return
    end

    -- Check if response status is non-2xx
    if lua_resty_redis.check_response_status(status) then
        local failures = lua_resty_redis.get_vault_failures(client_ip)
        local new_failures = failures + 1
        
        lua_resty_redis.increment_vault_failures(client_ip)
        
        ngx.log(ngx.WARN, "Vault path failure for IP ", client_ip, 
                ", failures: ", new_failures, "/", MAX_VAULT_FAILURES)

        -- Block IP if threshold exceeded
        if new_failures >= MAX_VAULT_FAILURES then
            lua_resty_redis.block_ip(client_ip)
            lua_resty_redis.reset_failures(client_ip)
            
            -- Sync blocklist to other instances
            lua_resty_redis.sync_blocklist()
        end
    else
        -- Reset failure count on successful response
        lua_resty_redis.reset_failures(client_ip)
    end
end

-- Called on each request (access phase)
local function access()
    return check_rate_limit()
end

-- Called on response (body_filter phase for status code)
local function body_filter()
    local status = tonumber(ngx.var.status)
    if status then
        handle_response(status)
    end
end

-- Called on log phase to sync periodically
local function log()
    -- Sync blocklist periodically
    lua_resty_redis.sync_blocklist()
    
    -- Cleanup expired data (optional, can be handled by Redis TTL)
    lua_resty_redis.decrement_all_counts()
end

return {
    access = access,
    body_filter = body_filter,
    log = log
}