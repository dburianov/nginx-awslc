# Architecture

How the image is built and what it contains at runtime.

## Build stages

`Dockerfile.awslc` is a two-stage build.

### `nginx_awslc_build`

Everything needed to produce nginx. In order:

1. **Base packages.** Ubuntu 24.04 with the compiler toolchain, PCRE, XSLT,
   GeoIP, Lua 5.1, and the libraries the third-party modules need.
2. **Go toolchain.** Pulled from go.dev into `/usr/local/go`. Deleted again in
   the final stage — it is only needed to build something along the way.
3. **Source clones.** ~25 repositories into `/usr/src/`. Only nginx, AWS-LC and
   ModSecurity are cloned at a ref; the rest track their default branches (see
   [REVIEW.md](REVIEW.md), item 2).
4. **Local sources copied in.** `ngx_http_ssl_fingerprint/` and `patches/`.
5. **LuaJIT**, built and installed to `/usr/local`.
6. **ModSecurity**, with submodules, built and installed.
7. **libmaxminddb**, via CMake.
8. **njs**, built and installed to `/usr/local/bin`.
9. **AWS-LC.** The ClientHello patch is applied here, then CMake + Ninja,
   installed to `/usr/local/ssl`. This is the stage that `cmake3` used to break.
10. **openresty nginx patches**, fetched and applied.
11. **nginx**, configured with ~30 `--with-*` flags and ~20 `--add-module`
    flags, then built and installed to `/usr/local/nginx`.
12. **Runtime library collection.** `ldd` output is copied into
    `/usr/local/nginx/lib/`, shared libraries are stripped, and the Go
    toolchain plus ModSecurity headers are removed.

`RUN /usr/local/nginx/sbin/nginx -V` at the end is a deliberate tripwire: if
the build produced a binary that will not run, the build fails here rather than
in the runtime stage.

### `nginx-release`

A fresh Ubuntu 24.04. `/usr/local` is copied wholesale from the build stage,
plus four helper stages:

| Stage | Provides |
|---|---|
| `dburianov/modsecurity_rules` | OWASP CRS rules under `/usr/local/modsecurity` |
| `dburianov/geoip` | GeoIP databases under `/usr/local/nginx/geoip` |
| `dburianov/curl` | A curl built against the bundled OpenSSL, plus `httpstat.sh` |
| `dburianov/openssl` | `/usr/local/ssl/` — note this *replaces* the AWS-LC install |

That last row is worth understanding: the runtime stage takes `/usr/local/ssl`
from `dburianov/openssl`, not from the AWS-LC build stage. nginx itself is
statically linked against the AWS-LC headers it was compiled with, but the
`openssl` binary and `openssl.cnf` on `PATH` come from the helper image.

Configuration under `conf/` is copied to both `/usr/local/nginx/conf.docker`
(the template) and `/usr/local/nginx/conf` (the live copy).

## Runtime layout

```
/usr/local/nginx/sbin/nginx      the binary
/usr/local/nginx/conf/           live configuration (VOLUME)
/usr/local/nginx/conf.docker/    shipped templates
/usr/local/nginx/modules/        dynamic modules
/usr/local/nginx/lib/            collected shared libraries
/usr/local/nginx/geoip/          GeoIP databases
/usr/local/nginx/lua.docker/     bundled Lua
/usr/local/ssl/                  OpenSSL from the helper stage
/usr/local/curl/                 curl from the helper stage
/docker-entrypoint.sh            entrypoint
```

`/usr/local/nginx/logs/access.log` and `error.log` are symlinks to
`/dev/stdout` and `/dev/stderr`, matching the `--http-log-path` and
`--error-log-path` configure flags.

Declared volumes: `conf`, `html`, `lua`, `logs`, `cache`.

Exposed ports: `80/tcp`, `443/tcp`, `443/udp` (QUIC), `1935/tcp` (RTMP).

## Entrypoint

`/docker-entrypoint.sh` runs before nginx:

1. Checks `/tmp/nginx` is writable.
2. Reads the DNS resolvers from `/etc/resolv.conf` into `DNS_RESOLVERS`.
3. Derives a worker count from the cgroup CPU limit — cgroup v1 *and* v2,
   taking the minimum across online CPUs, cpuset, and quota — and writes it to
   `/tmp/nginx/conf.d.inc/worker_processes.conf.inc`.
4. Generates a self-signed EC certificate under
   `/tmp/nginx/conf.d.inc/ssl/` if none is configured.
5. Runs `nginx -t`.
6. `exec "$@"` — by default `/usr/local/nginx/sbin/nginx -g "daemon off;"`.

The worker-count derivation is the useful part: it means `worker_processes
auto` inside a CPU-limited container does not oversubscribe.

The script has known defects; see [REVIEW.md](REVIEW.md), item 5.

## Configuration

`conf/` is copied into the image and merged over `/usr/local/nginx/conf`.
`conf/conf.d.inc/` holds includable fragments, including several JSON log
format versions (`logformat.logs_json_v1_1` through `v2_4`, plus `_flat`
variants) and `otel-nginx.toml`.

The Dockerfile normalises one of these at build time:

```dockerfile
cp -f conf.docker/conf.d.inc/ocsp.conf.quictls.inc \
      conf.docker/conf.d.inc/ocsp.conf.inc
```

so that `ocsp.conf.inc` reflects the QuicTLS/AWS-LC variant.

## The fingerprint module

`ngx_http_ssl_fingerprint/` is a third-party add-on compiled into nginx via
`--add-module`. It is described in full in
[SSL-FINGERPRINT.md](SSL-FINGERPRINT.md), including the fact that it is not
yet wired up.

The library (`ngx_ssl_fingerprint.c`) has no nginx dependency by design, which
is what allows it to be unit-tested without building nginx.
