# nginx-awslc (GHCR)

Nginx built against [AWS-LC](https://github.com/aws/aws-lc) with HTTP/3, a
large third-party module set, and JA3/JA4 TLS client fingerprinting.

```bash
docker pull ghcr.io/dburianov/nginx-awslc:latest
```

## Contents

- nginx `release-1.31.11` + AWS-LC `v5.16.0`
- HTTP/2 and HTTP/3 (QUIC) with ALPN (`h2`, `h3`)
- ModSecurity WAF with the OWASP Core Rule Set
- LuaJIT scripting, Brotli, GeoIP2, VTS, RTMP, njs
- 20+ third-party modules compiled in
- cgroup-aware `worker_processes` derivation at startup
- `linux/amd64` and `linux/arm64`

## Fingerprinting status

The JA3/JA4 computation library is complete and unit-tested against the
[salesforce/ja3](https://github.com/salesforce/ja3) reference vectors, but the
nginx module exposing `$ssl_ja3` / `$ssl_ja4` is **not yet wired to it**. The
current variables come from the negotiated cipher, not the captured ClientHello,
and will not match published JA3/JA4 values.

Details and the fix plan:
<https://github.com/dburianov/nginx-awslc/blob/main/docs/SSL-FINGERPRINT.md#current-limitations>

## Tags

`latest`, `YYYYMMDDHHMM`, `<nginx>-<awslc>` (e.g. `release-1.31.11-v5.16.0`),
and `sha-<short>`.

The same tags are published to Docker Hub as `dburianov/nginx-awslc`.

## Source

<https://github.com/dburianov/nginx-awslc>
