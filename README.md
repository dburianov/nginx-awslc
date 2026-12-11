# nginx-awslc

Nginx built against [AWS-LC](https://github.com/aws/aws-lc) with HTTP/3, a
large module set, and JA3/JA4 TLS client fingerprinting.

Published for `linux/amd64` and `linux/arm64` to
[Docker Hub](https://hub.docker.com/r/dburianov/nginx-awslc) and
[GitHub Container Registry](https://github.com/dburianov/nginx-awslc/pkgs/container/nginx-awslc).

> **Status of the fingerprinting module.** The JA3/JA4 computation library is
> complete and unit-tested against the reference vectors, but the nginx-facing
> module is **not yet wired to it**. See
> [docs/SSL-FINGERPRINT.md](docs/SSL-FINGERPRINT.md#current-limitations) for
> exactly what works today.

## Quick start

```bash
docker run -d \
  --name nginx-awslc \
  -p 80:80 -p 443:443/tcp -p 443:443/udp \
  -v "$PWD/nginx.conf:/usr/local/nginx/conf/nginx.conf:ro" \
  -v "$PWD/ssl:/usr/local/nginx/conf/ssl:ro" \
  dburianov/nginx-awslc:latest
```

The entrypoint renders the configuration under
`/usr/local/nginx/conf.docker` and starts nginx in the foreground. Logs go to
stdout/stderr.

Verify what you got:

```bash
docker run --rm --entrypoint="" dburianov/nginx-awslc:latest nginx -V
```

## Pinned versions

`versions.env` is the single source of truth. The Makefile, `build-awslc.sh`
and the CI workflow all read it, so they cannot drift apart.

| Component | Version | Notes |
|---|---|---|
| nginx | `release-1.31.11` | cloned by tag at build time |
| AWS-LC | `v5.16.0` | **v5.x or newer is required** — see below |
| openresty patch set | `1.31.4` | `NGINX_PATCHES_VERSION` in `Dockerfile.awslc` |

The patch-set version deliberately lags `NGINX_VERSION`: openresty only
publishes `patches/nginx/<ver>/` for releases it has shipped, and that list
trails the nginx tags. Bump it only after checking the
[upstream tree](https://github.com/openresty/openresty/tree/master/patches/nginx).

**Why AWS-LC v5.x is mandatory.** The fingerprint module needs the cipher,
extension, curve and ALPN values a client *offered* in its ClientHello. Stock
AWS-LC exposes only what was eventually *negotiated*. The build applies
`patches/aws-lc-client-hello-components.patch` to export them, and that patch
relies on the `ssl/libssl.txt` symbol registry that only exists from v5.x
onwards — it does not apply to the v1.x releases.

## What's inside

- **HTTP/2 and HTTP/3 (QUIC)** with ALPN (`h2`, `h3`)
- **ModSecurity WAF** (connector + `dburianov/modsecurity_rules` base stage)
- **Lua scripting** via LuaJIT, plus `lua-resty-core` and `lua-resty-lrucache`
- **Brotli** compression, **GeoIP2**, **VTS** metrics, **RTMP**, **njs**
- **20+ third-party modules** — the full list is the `--add-module` block in
  [`Dockerfile.awslc`](Dockerfile.awslc)
- Multi-stage build; the runtime stage ships only what nginx needs

Three prebuilt helper stages are pulled in as base images:
`dburianov/modsecurity_rules`, `dburianov/geoip` and `dburianov/openssl`
(the `dburianov/curl` stage is present in the Dockerfile but commented out).

## TLS fingerprinting (JA3 / JA4)

The repository carries a standalone JA3/JA4 implementation in
[`ngx_http_ssl_fingerprint/`](ngx_http_ssl_fingerprint). It has no nginx
dependency, so it can be built and tested on its own:

```bash
cd ngx_http_ssl_fingerprint
cc -I. -o /tmp/test_fingerprint test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto
/tmp/test_fingerprint
# 28 checks, 0 failures
```

It is verified against the reference JA3 vectors published with
[salesforce/ja3](https://github.com/salesforce/ja3), and a pinned JA4 fixture
reproduces as `t13d0205h2_f54dd463d39b_675b29d69375`.

**Read this before relying on `$ssl_ja3` / `$ssl_ja4`.** The variables are
registered by `ngx_http_ssl_fingerprint_module`, but that module currently
derives its values from the *negotiated* cipher via `SSL_get_current_cipher()`
rather than from the captured ClientHello, and its `config` file does not
compile `ngx_ssl_fingerprint.c` into the build. The two are not connected yet.
The full picture, including the intended fix, is in
[docs/SSL-FINGERPRINT.md](docs/SSL-FINGERPRINT.md).

## Configuration

The module accepts a per-location flag and registers two variables:

```nginx
http {
    ssl_fingerprint on;

    log_format fingerprint '$remote_addr $ssl_ja3 $ssl_ja4 $request';
    access_log /var/log/nginx/access.log fingerprint;

    server {
        listen 443 ssl;
        listen 443 quic reuseport;

        ssl_certificate     /usr/local/nginx/conf/ssl/cert.pem;
        ssl_certificate_key /usr/local/nginx/conf/ssl/key.pem;
        ssl_protocols       TLSv1.2 TLSv1.3;

        location / {
            add_header X-JA3 $ssl_ja3;
            add_header X-JA4 $ssl_ja4;
        }
    }
}
```

Both variables are unset (`not_found`) on plaintext connections, so guard any
directive that depends on them.

## Building

```bash
# Local, single platform
./build-awslc.sh local

# Multi-arch (amd64 + arm64)
./build-awslc.sh build

# Multi-arch and push
./build-awslc.sh push

# Show the pinned versions
./build-awslc.sh versions
```

`make -f Makefile.awslc` offers the same operations. See
[docs/BUILDING.md](docs/BUILDING.md) for the full reference.

## Documentation

| Document | Contents |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Build stages, layer layout, runtime layout |
| [docs/BUILDING.md](docs/BUILDING.md) | Local and CI builds, version pinning |
| [docs/SSL-FINGERPRINT.md](docs/SSL-FINGERPRINT.md) | JA3/JA4 design, AWS-LC patch, current limits |
| [docs/RELEASE.md](docs/RELEASE.md) | Cutting a release, tag scheme, checklist |
| [docs/REVIEW.md](docs/REVIEW.md) | Known issues and the recommended fix order |
| [docs/scratch-build-notes.md](docs/scratch-build-notes.md) | Ad-hoc build/run commands |

## CI

`.github/workflows/tests.yml` runs on every push and pull request: the
fingerprint unit tests (plain, `-Werror`, and under ASan/UBSan), shell
syntax/lint, and advisory hadolint and yamllint.

`.github/workflows/build.yml` builds and pushes the multi-arch image on
changes to the build inputs, weekly on a schedule, and on demand via
`workflow_dispatch`.

## License

The repository itself is licensed under the [BSD 2-Clause License](LICENSE),
matching the `org.opencontainers.image.licenses` label applied to the built
image. Bundled components keep their own licenses:

- nginx — BSD-2-Clause
- AWS-LC — Apache-2.0 / ISC
