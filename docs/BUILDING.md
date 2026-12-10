# Building

## Prerequisites

- Docker with Buildx and QEMU (for multi-arch builds)
- `versions.env` present — every build path reads it

Run everything from the repository root; the scripts use relative paths.

## Version pinning

`versions.env` is the single source of truth:

```
NGINX_VERSION=release-1.31.11
AWS_LC_VERSION=v5.16.0
```

All three build entry points read it, so they cannot drift apart:

| Entry point | How it reads versions.env |
|---|---|
| `.github/workflows/build.yml` | `grep`/`cut` into `$GITHUB_OUTPUT`, passed as `--build-arg` |
| `build-awslc.sh` | `read_version()` helper |
| `Makefile.awslc` | `$(shell grep ...)` in the `?=` defaults |

The workflow deliberately does **not** `source` the file — `versions.env` is
data, and sourcing it would let a malformed value execute arbitrary shell in
the runner.

A fourth knob lives in `Dockerfile.awslc`:

```dockerfile
ARG NGINX_PATCHES_VERSION=1.31.4
```

This is the revision of the **openresty** nginx patch set, and it intentionally
lags `NGINX_VERSION`. openresty only publishes
`patches/nginx/<ver>/` for releases it has shipped; as of this writing the
newest directory is `1.31.9` while nginx is at `release-1.31.11`. Do not "fix"
the mismatch by bumping this to match nginx — check
[the upstream tree](https://github.com/openresty/openresty/tree/master/patches/nginx)
first.

### AWS-LC v5.x is not optional

`patches/aws-lc-client-hello-components.patch` exports the ClientHello
component accessors that JA3/JA4 need. It depends on AWS-LC's
`ssl/libssl.txt` symbol registry, which only exists from v5.x onwards. Building
against a v1.x release will fail when the patch is applied.

## Local builds

```bash
# Single platform, loaded into the local docker daemon
./build-awslc.sh local

# Multi-arch (linux/amd64, linux/arm64), not pushed
./build-awslc.sh build

# Multi-arch and push
./build-awslc.sh push

# Print the pinned versions and exit
./build-awslc.sh versions
```

`./build-awslc.sh help` lists every flag. Notably `-N`/`--nginx` and
`-A`/`--awslc` override the pinned versions for a one-off build, and
`-r`/`--registry` and `-n`/`--name` retarget the image.

The same operations exist as make targets:

```bash
make -f Makefile.awslc build
make -f Makefile.awslc local-build
make -f Makefile.awslc push PUSH=true
make -f Makefile.awslc versions
make -f Makefile.awslc help
```

Note the `-f`: the file is `Makefile.awslc`, not `Makefile`, so plain `make`
will not find it.

Override versions per invocation:

```bash
./build-awslc.sh build -N release-1.31.9 -A v5.15.0
make -f Makefile.awslc build NGINX_VERSION=release-1.31.9 AWS_LC_VERSION=v5.15.0
```

## Multi-arch notes

The build targets `linux/amd64` and `linux/arm64`. On a non-arm64 host the arm64
half runs under QEMU, which is slow — a full build can take well over an hour,
most of it in the LuaJIT, ModSecurity and AWS-LC stages.

For a faster inner loop, build one platform and load it locally:

```bash
docker buildx build --platform linux/amd64 --load -f Dockerfile.awslc -t nginx-awslc:dev .
```

## CI

### `tests.yml`

Runs on push to `main`, on pull requests, and on demand. Four jobs:

| Job | Gate |
|---|---|
| `fingerprint` | Unit tests, plain + `-Wall -Wextra -Werror` + ASan/UBSan |
| `shell` | `bash -n` on both scripts (hard), `shellcheck --severity=error` on `build-awslc.sh` (hard), advisory on `docker-entrypoint.sh` |
| `dockerfile` | hadolint, **advisory** (`failure-tolerance: true`) |
| `yaml` | yamllint `-d relaxed` over `.github/workflows` |

hadolint is advisory because `Dockerfile.awslc` predates the current lint
baseline and carries accepted violations; the list is tracked in
[REVIEW.md](REVIEW.md).

### `build.yml`

Builds and pushes the multi-arch image. Triggers:

- push to `main` touching `versions.env`, `Dockerfile.awslc`,
  `ngx_http_ssl_fingerprint/**`, `patches/**`, `conf/**`,
  `docker-entrypoint.sh`, or the workflow itself
- weekly, Monday 03:00 UTC, to pick up base-image security updates
- `workflow_dispatch`, with optional version overrides

It pushes to both Docker Hub and GHCR from a single
`docker/metadata-action` invocation, so the two can never diverge. Tags are
described in [RELEASE.md](RELEASE.md).

Required secrets for the Docker Hub leg:

| Secret | Purpose |
|---|---|
| `DOCKERHUB_USERNAME` | Docker Hub account |
| `DOCKERHUB_TOKEN` | Docker Hub access token |

The GHCR leg uses the built-in `GITHUB_TOKEN`; no extra secret is needed, but
the job needs `packages: write`, which is set on the job.

Concurrent runs on the same ref are serialised rather than cancelled, because a
rebuild takes over an hour and two runs would fight over the GHA layer cache.

## Action pinning

Every action in both workflows is pinned to a full commit SHA with a trailing
version comment:

```yaml
uses: actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1 # v7.0.1
```

To bump one, resolve the new SHA and update both halves:

```bash
git ls-remote --tags https://github.com/<owner>/<repo> 'refs/tags/v*' | sort -V | tail
```

Dependabot (`.github/dependabot.yml`) does this weekly for both the
`github-actions` and `docker` ecosystems.
