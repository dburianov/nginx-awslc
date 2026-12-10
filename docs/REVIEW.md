# Code review

Findings from reviewing the repository, with the fixes already applied and the
ones still outstanding.

Everything listed under "Fixed" was verified by running something — a build, a
test, a lint, or a network check — not by reading alone. The "Open" items are
ordered by how much they matter, not by how hard they are.

## Fixed

### Build correctness

**`cmake3` does not exist on Ubuntu 24.04.** `Dockerfile.awslc` invoked
`cmake3 -GNinja` to configure AWS-LC. The `cmake` package installs `cmake`;
there is no `cmake3` binary. The AWS-LC stage could never have completed, which
means the image had not been built from this Dockerfile in a long time. Changed
to `cmake`.

**Silent patch-download failure.** The three openresty nginx patches were
fetched with `curl -s`, which writes the 404 body into the output file and
exits 0. `patch` would then fail much later with a misleading message. Changed
to `curl -fsSL` so a missing patch fails immediately. All six URLs
(3 patches x 2 candidate versions) were checked and return 200.

**Hardcoded patch version.** The patch URLs hardcoded `1.31.4` while
`NGINX_VERSION` was `release-1.31.2` and `versions.env` said `release-1.31.10`.
Extracted to an `NGINX_PATCHES_VERSION` build arg (still defaulting to `1.31.4`
to preserve current behaviour) with a comment explaining why it must lag
nginx. It is *not* derived from `NGINX_VERSION`, because openresty's patch tree
only goes up to `1.31.9` — deriving it would 404.

### Workflow correctness

**`source versions.env` in CI.** `.github/workflows/build.yml` sourced the file
twice and interpolated `github.event.inputs.*` directly into the script body.
That is a shell-injection path: a dispatch input containing `"; rm -rf /; #`
would have been parsed as shell. Rewritten to read the file with `grep`/`cut`
and to pass dispatch inputs through step `env:` blocks, so nothing
user-supplied is ever parsed as shell. The resolution logic was tested
locally against four cases: no override, dispatch override, a pre-v5 AWS-LC
(warns), and a missing `versions.env` (fails loudly).

**Unpinned action refs.** `actions/checkout@v4`, `docker/*-action@v3` and
`docker/build-push-action@v6` were mutable tags. All refs in both workflows are
now pinned to full commit SHAs with a trailing version comment, resolved via
`git ls-remote --tags`. The checkout SHA was cross-checked against the pin
already used in `_.github/.github/workflows/tests.yml`.

**Single-registry build.** Only Docker Hub was pushed to. `build.yml` now
pushes to Docker Hub and GHCR from one `docker/metadata-action` invocation, and
gains a `sha-<short>` tag, OCI labels, and per-ref concurrency control.

### Version drift

`versions.env`, `Dockerfile.awslc`, `Makefile.awslc` and `build-awslc.sh` each
carried their own copy of the nginx version, and they disagreed: `1.31.10`,
`1.31.2`, `1.31.2` and `1.31.4` respectively, with help text quoting a fifth
value and a `versions` / `show_versions` listing releases that no longer exist
(`1.29.5`, `v1.67.0`, ...).

`versions.env` is now the only place the versions are written down. The
Makefile reads it with `$(shell grep ...)`, `build-awslc.sh` with a
`read_version()` helper, and the workflow with `grep`/`cut`. `build-awslc.sh`
also gained an explicit error when it cannot resolve a version, instead of
passing an empty `--build-arg` to docker.

`versions.env` itself was stale (`release-1.31.10`); the vendored tree is
`release-1.31.11` (`nginx_version 1031011`) and that tag exists upstream, so it
was bumped.

### Documentation

`DOCKER_HUB_DESCRIPTION.md` and `DOCKER_HUB_SHORT_DESCRIPTION.txt` claimed
"nginx 1.29.3" and "OpenSSL 3.0.13", listed a `nginx-vod-module` that the
Dockerfile itself marks as 404, and showed a JA4 example in a format the
implementation does not produce. Rewritten against the actual build.

`readme.md` (lowercase) held ad-hoc build notes and collided case-insensitively
with the canonical `README.md` that GitHub renders. Moved to
`docs/scratch-build-notes.md`; a proper `README.md` was written.

## Open

### 1. The fingerprint module is not wired to the library (high)

The headline feature of the image does not work. `ngx_ssl_fingerprint.c` is
complete and passes 28 checks, but the nginx module never compiles or calls it,
and `$ssl_ja3` / `$ssl_ja4` are computed from the *negotiated* cipher instead
of the captured ClientHello.

This is the largest gap between what the repository advertises and what it
does. Full detail and the fix sequence are in
[SSL-FINGERPRINT.md](SSL-FINGERPRINT.md#current-limitations).

### 2. Builds are not reproducible (high)

24 `git clone` lines in `Dockerfile.awslc` have no `-b` or `--branch`, so they
track each project's default branch at build time. Two builds of the same
commit produce different binaries, and a breaking change upstream breaks the
build with no local cause.

Four base stages are also `:latest`:

```dockerfile
FROM dburianov/modsecurity_rules:latest AS modsecurity_rules
FROM dburianov/geoip:latest             AS geoip
FROM dburianov/curl:latest              AS curl
FROM dburianov/openssl:latest           AS openssl
```

Pinning the module clones to tags or SHAs, and the helper stages to digests,
would make the weekly rebuild schedule meaningful rather than merely risky.

### 3. `--with-debug` in a production image (medium)

`Dockerfile.awslc` configures nginx with `--with-debug`. That is fine for
troubleshooting but ships debug-only code paths and bloats the binary. It
should either be dropped or exposed as a build arg.

### 4. `.gitignore` is a Terraform template (medium)

`.gitignore` contains Terraform rules (`**/*.tfstate`, `*.tfvars`, `crash.log`,
...) and nothing about this project. Meanwhile
`gl-secret-detection-report.json`, `README_orig.md`, `README_orig_1.md`, `_`,
`file`, `old/`, `to_do`, `manual.build*` and `rebuild/` are all untracked
scratch. Replace the file with rules that match the repository.

### 5. `docker-entrypoint.sh` bugs and lint debt (medium)

The script does two genuinely useful things — it derives `worker_processes`
from the container's cgroup CPU limit (handling both cgroup v1 and v2, taking
the minimum of online/cpuset/quota), and it generates a self-signed EC cert so
a TLS listener can come up without user-supplied material. It then runs
`nginx -t` and `exec "$@"`.

Concrete defects, in order of impact:

- **Line 3 uses `$ME` before it is set.** `ME` is assigned on line 12, but the
  writability check on line 3 references it, so the error message prints an
  empty name. The check also `exit 0`s on failure — a read-only `/tmp/nginx`
  should be fatal, not a silent success.
- **Line 203 embeds a profane organisation name in the self-signed
  certificate subject.** It is visible to anyone who inspects the generated
  cert (`openssl x509 -subject`), which is not a good look in a published
  image. Replace it with a neutral placeholder.
- **The `nginx -t` result is ignored.** Line 212 runs the config test but does
  not check its exit status, so a broken configuration is not reported before
  `exec`. Under `set -e` this would be caught, but the script does not set
  `set -e`.
- **`LC_ALL=C` (line 11) and `PATH=` (line 13) are not exported.** The `PATH`
  is re-exported later on line 193, so that one is harmless, but `LC_ALL` never
  takes effect.
- **`get_cgroup_v2_path` is called twice** (lines 179 and 180), duplicating the
  mountinfo scan.
- Various style issues: unquoted expansions, `cat | grep` instead of
  `grep < file`, and `seq $(...)` where a range would do.

The CI `shell` job reports these without failing. The first two bullets are
worth fixing regardless of the lint noise.

### 6. Orphaned Dockerfiles (low)

`Dockerfile.final`, `Dockerfile.final.mini`, `Dockerfile.nginx.nginx_otel`,
`Dockerfile.nginx.otel_nginx` and `Dockerfile.nginx.post` are untracked and
unreferenced except by `.gitlab-ci/.build_script_v2.yml`. Either bring them
under version control with a documented purpose or delete them.

### 7. Leftovers from other repositories (low)

This repository was assembled by copying from siblings, and several files still
describe those projects rather than this one. The `.github/` community files
have now been rewritten for `nginx-awslc`, but the copies they came from are
still on disk and untracked:

- **`_.github/`** — a verbatim copy of `dburianov/secret_detection_ai`'s
  `.github/` tree: `CODEOWNERS`, `CONTRIBUTING.md`, `SECURITY.md`,
  `PULL_REQUEST_TEMPLATE.md`, `ISSUE_TEMPLATE/`, a `dependabot.yml` for
  `pip`/`gomod`/`cargo`, and a `workflows/tests.yml` that sets up Python 3.12
  and Go. Nothing here applies to this repo. Its useful parts have been
  migrated into `.github/`; the directory itself is now dead.
- **`.gitlab-ci.yml` and `.gitlab-ci/`** — the GitLab pipeline from a
  GitLab-hosted sibling. `origin` is GitHub, so these are unused. Note that
  `.gitlab-ci/.build_script_v2.yml` is the only thing referencing the orphaned
  Dockerfiles in item 6, so decide both together.
- **`.gitignore`** — see item 4.

These are untracked, so deleting them is **not recoverable via git**. Remove
them deliberately, once you are sure nothing in them is still wanted.

## Suggested order

1. Wire the fingerprint module (item 1) — it is the feature the repository is
   named for.
2. Pin the clones and base images (item 2) — everything else gets easier to
   reason about once builds are reproducible.
3. Decide on `--with-debug` and fix `.gitignore` (items 3, 4).
4. Clean up the lint debt and the orphaned files (items 5, 6, 7).
