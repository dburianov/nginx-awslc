# Nginx with AWS-LC, HTTP/3 and TLS client fingerprinting

A multi-stage build of nginx against [AWS-LC](https://github.com/aws/aws-lc),
Amazon's cryptographic library, with HTTP/3 support, a large third-party module
set, and JA3/JA4 TLS client fingerprinting.

Available for `linux/amd64` and `linux/arm64`.

## What you get

- **nginx `release-1.31.11`** built with **AWS-LC `v5.16.0`**
- **HTTP/2 and HTTP/3 (QUIC)** with ALPN negotiation (`h2`, `h3`)
- **ModSecurity WAF** with the OWASP Core Rule Set preinstalled
- **Lua scripting** via LuaJIT, with `lua-resty-core` and `lua-resty-lrucache`
- **Brotli**, **GeoIP2**, **VTS metrics**, **RTMP**, **njs**
- **20+ third-party modules** compiled in
- **cgroup-aware worker sizing** — the entrypoint reads the container's CPU
  limit and sets `worker_processes` accordingly, so a CPU-limited container
  does not oversubscribe
- Logs to stdout/stderr, QUIC on 443/udp, RTMP on 1935

## TLS fingerprinting

The image ships the JA3/JA4 implementation from the
[repository](https://github.com/dburianov/nginx-awslc/tree/main/ngx_http_ssl_fingerprint),
which is unit-tested against the reference vectors published with
[salesforce/ja3](https://github.com/salesforce/ja3).

> **Please read before using `$ssl_ja3` / `$ssl_ja4` for anything security
> relevant.** The computation library is complete and verified, but the nginx
> module that exposes it as variables is **not yet wired to it**. The current
> variables are derived from the negotiated cipher rather than the captured
> ClientHello, so they do not match published JA3/JA4 values. See
> [the limitations section](https://github.com/dburianov/nginx-awslc/blob/main/docs/SSL-FINGERPRINT.md#current-limitations)
> for detail and the fix plan.

The intended JA4 output format is:

```
t13d0205h2_f54dd463d39b_675b29d69375
```

That is `<proto><version><sni><cipher count><extension count><alpn>` followed
by two 12-character SHA-256 prefixes — one over the sorted cipher list, one
over the sorted extension list and signature algorithms.

## Quick start

```bash
docker run -d \
  --name nginx-awslc \
  -p 80:80 -p 443:443/tcp -p 443:443/udp \
  -v "$PWD/nginx.conf:/usr/local/nginx/conf/nginx.conf:ro" \
  -v "$PWD/ssl:/usr/local/nginx/conf/ssl:ro" \
  dburianov/nginx-awslc:latest
```

Check what you actually got:

```bash
docker run --rm --entrypoint="" dburianov/nginx-awslc:latest nginx -V
```

## Configuration example

```nginx
http {
    ssl_fingerprint on;

    log_format fingerprint '$remote_addr $ssl_ja3 $ssl_ja4 $request';
    access_log /dev/stdout fingerprint;

    server {
        listen 443 ssl;
        listen 443 quic reuseport;

        ssl_certificate     /usr/local/nginx/conf/ssl/cert.pem;
        ssl_certificate_key /usr/local/nginx/conf/ssl/key.pem;
        ssl_protocols       TLSv1.2 TLSv1.3;

        add_header Alt-Svc 'h3=":443"; ma=86400';

        location / {
            proxy_pass http://backend;
        }
    }
}
```

Both variables are unset on plaintext connections.

## Tags

| Tag | Meaning |
|---|---|
| `latest` | Most recent build from the default branch |
| `YYYYMMDDHHMM` | UTC build timestamp |
| `release-1.31.11-v5.16.0` | Pinned nginx and AWS-LC versions |
| `sha-<short>` | Built from that commit |

Use the version-pair tag when you need reproducibility; `latest` moves.

## Also published on GHCR

```bash
docker pull ghcr.io/dburianov/nginx-awslc:latest
```

## Source

https://github.com/dburianov/nginx-awslc

Build notes and the review backlog live in `docs/` in the repository.

## License

- nginx — BSD-2-Clause
- AWS-LC — Apache-2.0 / ISC
- Third-party modules carry their own licenses
