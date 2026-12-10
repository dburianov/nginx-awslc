# Nginx + Lua Rate Limiter with Redis Sync

This solution implements IP-based rate limiting for nginx using Lua, with Redis for synchronization across multiple instances.

## Features

- **Vault Path Protection**: Blocks IPs that make requests to `/vault/path/*` and receive non-2xx responses
- **Redis Sync**: Blocklists are synced across multiple nginx instances
- **Configurable Thresholds**: Adjust failure thresholds and block duration via environment variables
- **Dynamic Blocklist**: Admin endpoints to manage blocked IPs

## Architecture

```
┌─────────────┐
│   Client    │
└──────┬──────┘
       │
       ▼
┌─────────────────────────────────────┐
│           Nginx + Lua               │
│  ┌──────────────────────────────┐   │
│  │   rate_limiter.lua           │   │
│  │   - Check if IP is blocked   │   │
│  │   - Track vault failures     │   │
│  │   - Sync blocklist to Redis  │   │
│  └──────────────────────────────┘   │
└──────────────┬──────────────────────┘
               │
               ▼
        ┌─────────────┐
        │    Redis    │
        │  (Sync)     │
        └──────┬──────┘
               │
       ┌───────┴───────┐
       │               │
       ▼               ▼
  ┌──────────┐    ┌──────────┐
  │ Nginx #1 │    │ Nginx #2 │
  └──────────┘    └──────────┘
```

## Configuration

| Environment Variable | Default | Description |
|----------------------|---------|-------------|
| `REDIS_HOST` | `127.0.0.1` | Redis host |
| `REDIS_PORT` | `6379` | Redis port |
| `MAX_VAULT_FAILURES` | `5` | Number of failures before blocking |
| `BLOCK_DURATION` | `300` | Block duration in seconds |
| `SYNC_INTERVAL` | `5` | Sync interval in seconds |
| `WINDOW_SIZE` | `60` | Request window size in seconds |

## Quick Start

```bash
cd not-git/nginx-lua-rate-limit

# Start Redis and Nginx
docker-compose up -d

# Test the setup
curl http://localhost/health
```

## Testing the Rate Limiter

1. **Make requests to vault paths with failures:**
```bash
# Make 5+ failed requests to /vault/path/*
for i in {1..5}; do
  curl -s -o /dev/null -w "%{http_code}" http://localhost/vault/path/endpoint
done
```

2. **Verify IP is blocked:**
```bash
# Should return 403 Forbidden
curl -v http://localhost/vault/path/endpoint
```

3. **Check blocklist:**
```bash
# Get current blocklist
curl http://localhost/rate-limit/blocklist
```

## Admin Endpoints

| Endpoint | Method | Description |
|----------|--------|-------------|
| `/rate-limit/block?ip=<IP>` | GET | Block an IP |
| `/rate-limit/unblock?ip=<IP>` | GET | Unblock an IP |
| `/rate-limit/blocklist` | GET | Get list of blocked IPs |

## Scaling to Multiple Instances

1. Update `REDIS_HOST` in `docker-compose.yml` to point to your Redis instance
2. Deploy multiple nginx instances
3. All instances will share the same Redis-based blocklist

## Redis Data Structures

- `blocked_ips` (Set): Contains blocked IP addresses
- `rate_limit:<IP>` (Hash): Contains:
  - `vault_failures`: Count of vault path failures
  - `request_count`: Request count for rate limiting
- `sync_timestamp`: Last sync time for rate limiting sync

## Cleanup

```bash
# Stop all containers
docker-compose down

# Remove volumes (blocklists will be lost)
docker-compose down -v
```

## Notes

- The rate limiter only tracks failures for `/vault/path/*` endpoints
- Successful responses reset the failure counter
- Blocklist sync happens every `SYNC_INTERVAL` seconds
- Redis TTL ensures automatic cleanup of expired entries