# Contributing

Thanks for your interest in improving `nginx-awslc`!

## Ground rules

- **Never commit private keys, certificates or real hostnames** — not in
  code, tests, docs or issues. Use obvious dummies.
- **One logical change per PR.** The PR template mirrors the conventions below.
- Report security vulnerabilities privately — see [SECURITY.md](SECURITY.md).
- **Do not report a JA3/JA4 mismatch as a bug.** The module is not wired up
  yet; it is a documented limitation with a fix plan in
  [docs/SSL-FINGERPRINT.md](../docs/SSL-FINGERPRINT.md).

## Repository layout

| Path | What |
|---|---|
| `Dockerfile.awslc` | The two-stage image build |
| `versions.env` | **The single source of truth for versions** |
| `Makefile.awslc`, `build-awslc.sh` | Build and push wrappers |
| `docker-entrypoint.sh` | Container entrypoint |
| `ngx_http_ssl_fingerprint/` | JA3/JA4 library, module and tests |
| `patches/` | Patch applied to AWS-LC at build time |
| `conf/` | Shipped nginx configuration |
| `docs/` | Build, architecture, release and review notes |
| `.github/workflows/` | CI |

## Version pinning

`versions.env` is the only place versions are written. The Makefile, the shell
script and CI all read it. **Never hardcode a version** in a Dockerfile,
Makefile, script or workflow — that is how this repo drifted before, with four
files disagreeing about the nginx version.

```bash
# read, do not hardcode
grep '^NGINX_VERSION=' versions.env | cut -d= -f2
```

There is a separate `NGINX_PATCHES_VERSION` in `Dockerfile.awslc`. It is
deliberately **not** derived from `NGINX_VERSION`: openresty only publishes
patches for releases it has actually shipped, and that tree currently stops at
`1.31.9` while nginx is at `release-1.31.11`. Deriving one from the other
produces a 404. Check
<https://github.com/openresty/openresty/tree/master/patches/nginx> before
bumping it — see `docs/BUILDING.md`.

## Fingerprint tests

The library has no nginx dependency by design, so it builds and tests without
building nginx. Always run all three configurations:

```bash
cd ngx_http_ssl_fingerprint

cc -I. -o /tmp/fp test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto && /tmp/fp
cc -I. -Wall -Wextra -Werror -o /tmp/fp test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto && /tmp/fp
cc -I. -g -fsanitize=address,undefined -o /tmp/fp test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto && /tmp/fp
```

Each should print `28 checks, 0 failures`. The vectors come from
[salesforce/ja3](https://github.com/salesforce/ja3).

Note that passing these tests says nothing about `$ssl_ja3` / `$ssl_ja4` —
the nginx module does not call the library yet.

## Builds

```bash
./build-awslc.sh versions          # show resolved versions
make -f Makefile.awslc versions    # same, via make
./build-awslc.sh local             # single-arch, host platform
./build-awslc.sh push              # multi-arch, pushes
```

`local` uses plain `docker build` and builds for the host architecture only —
that is expected, since `--load` cannot load a multi-platform image. The
`push` paths use `buildx` with `--platform linux/amd64,linux/arm64`.

**If you change `Dockerfile.awslc` or the build scripts, keep both platforms
working.** Test arm64 explicitly if you can:

```bash
docker buildx build --platform linux/arm64 --load -f Dockerfile.awslc .
```

Note that four helper images are pulled as `:latest`
(`dburianov/{modsecurity_rules,geoip,curl,openssl}`). If an arm64 build fails
at a `FROM`, check those are still multi-arch:

```bash
docker buildx imagetools inspect dburianov/openssl:latest | grep -i platform
```

## Checks before pushing

```bash
cd ngx_http_ssl_fingerprint && cc -I. -Wall -Wextra -Werror -o /tmp/fp test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto && /tmp/fp
bash -n build-awslc.sh
bash -n docker-entrypoint.sh
yamllint -d relaxed .github/              # if YAML changed
```

CI (`.github/workflows/tests.yml`) runs the same checks. The shell job is a
hard gate on `build-awslc.sh`; `docker-entrypoint.sh` is advisory only, since
it carries known lint debt (see `docs/REVIEW.md`).

## Workflow files

Action refs are pinned to **full commit SHAs** with the version kept as a
trailing comment. Resolve SHAs with:

```bash
git ls-remote https://github.com/OWNER/REPO.git 'refs/tags/vN*'
```

Do not `source` `versions.env` in a workflow — read it with `grep`/`cut`. It
is a config file, not a script, and sourcing it is an injection path.

## Commits

Short, imperative subject lines (e.g. `bump aws-lc to v5.17.0`,
`fix patch url`). No required format beyond that — keep the history readable.
